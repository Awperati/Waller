import QtQuick
import QtQuick.Window
import org.kde.plasma.plasmoid
import org.kde.plasma.workspace.dbus as DBus
import org.kde.pipewire as PipeWire

WallpaperItem {
    id: root
    property int serial: -1
    property var state_: ({ kind: "none" })
    property bool alive: true
    readonly property string screenName: Screen.name

    function call(member, args, sig) {
        return DBus.SessionBus.asyncCall({ service: "org.waller.Waller", path: "/org/waller/Waller", iface: "org.waller.Waller", member: member, arguments: args, signature: sig });
    }
    // Asks for the current wallpaper and waits until it changes.
    function ask() {
        if (!alive) return;
        if (!screenName || root.width < 2) { again.start(); return; }
        const r = call("Wait", [screenName, Math.round(root.width * Screen.devicePixelRatio), Math.round(root.height * Screen.devicePixelRatio), serial], "(siii)");
        r.finished.connect(() => {
            if (!alive) return;
            if (r.isError) { again.start(); return; }
            try { const s = JSON.parse(String(r.value)); serial = s.serial; if (JSON.stringify(s) !== JSON.stringify(state_)) state_ = s; } catch (e) { console.warn("Waller:", e); again.start(); return; }
            Qt.callLater(ask);
        });
    }
    Timer { id: again; interval: 2000; onTriggered: root.ask() }
    Component.onCompleted: ask()
    Component.onDestruction: alive = false

    Rectangle { anchors.fill: parent; color: "black" }
    // Stream numbers get reused, so every change makes a fresh item.
    Repeater {
        model: root.state_.kind === "stream" ? [root.state_.serial + ":" + tries.count] : []
        delegate: PipeWire.PipeWireSourceItem {
            anchors.fill: parent
            nodeId: root.state_.node || 0
            allowDmaBuf: true
            Timer { interval: 2500; running: !parent.ready; onTriggered: if (tries.count < 100) tries.count++ }
        }
    }
    QtObject { id: tries; property int count: 0 }
    Loader {
        id: web
        anchors.fill: parent
        active: root.state_.kind === "web"
        source: "WebWallpaper.qml"
        onLoaded: { item.page = Qt.binding(() => root.state_.page || ""); item.bridge = Qt.binding(() => root.state_.bridge || ""); item.audioMuted = Qt.binding(() => !!root.state_.muted); }
    }
    // Watches clicks on the desktop without taking them from icons and menus.
    Item {
        parent: root.Window.contentItem
        anchors.fill: parent
        z: 1e6
        PointHandler {
            id: press
            acceptedButtons: Qt.LeftButton
            grabPermissions: PointerHandler.ApprovesTakeOverByAnything
            property bool was: false
            function tell(d) {
                const x = point.position.x / Math.max(1, parent.width), y = point.position.y / Math.max(1, parent.height);
                if (web.item) web.item.runJavaScript("window.__waller&&__waller.mouse(" + (d ? x : lx) + "," + (d ? y : ly) + "," + d + ")");
                else if (root.state_.kind === "stream") root.call("Button", [root.screenName, d ? x : lx, d ? y : ly, d], "(sddb)");
            }
            property real lx: 0
            property real ly: 0
            onPointChanged: if (active) { lx = point.position.x / Math.max(1, parent.width); ly = point.position.y / Math.max(1, parent.height) }
            onActiveChanged: { if (active) { lx = point.position.x / Math.max(1, parent.width); ly = point.position.y / Math.max(1, parent.height) } tell(active) }
        }
    }
}
