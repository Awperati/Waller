import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.plasma.workspace.dbus as DBus

ColumnLayout {
    property var configDialog
    property var wallpaperConfiguration
    QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: "Wallpapers and their settings are chosen in the Waller window." }
    QQC2.Button {
        text: "Open Waller"
        onClicked: DBus.SessionBus.asyncCall({ service: "org.waller.Waller", path: "/org/waller/Waller", iface: "org.waller.Waller", member: "OpenWindow", arguments: [], signature: "" })
    }
    Item { Layout.fillHeight: true }
}
