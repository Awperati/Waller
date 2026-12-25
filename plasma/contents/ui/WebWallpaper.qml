import QtQuick
import QtWebEngine

// Shows one web wallpaper. Used by the Plasma plugin and by plain windows.
WebEngineView {
    id: view
    property string page
    property string bridge
    property bool paused: false
    backgroundColor: "black"
    settings.localContentCanAccessFileUrls: true
    settings.localContentCanAccessRemoteUrls: true
    settings.playbackRequiresUserGesture: false
    settings.showScrollBars: false
    settings.webGLEnabled: true
    settings.focusOnNavigationEnabled: false
    onPageChanged: Qt.callLater(open)
    onBridgeChanged: Qt.callLater(open)
    function open() {
        if (!page || !bridge) return;
        userScripts.collection = [{ name: "waller", sourceCode: bridge, injectionPoint: WebEngineScript.DocumentCreation, worldId: WebEngineScript.MainWorld, runsOnSubFrames: false }];
        url = page;
    }
    onContextMenuRequested: request => request.accepted = true
    onNewWindowRequested: request => Qt.openUrlExternally(request.requestedUrl)
    onRenderProcessTerminated: retry.start()
    Timer { id: retry; interval: 3000; onTriggered: view.reload() }
    onJavaScriptConsoleMessage: (level, message, line, source) => { if (level > 1) console.warn("web wallpaper:", message, source + ":" + line) }
}
