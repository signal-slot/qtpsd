import QtQuick

Item {
    height: 200
    width: 300
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        source: "images/background.png"
        width: 300
        x: 0
        y: 0
    }
    Image {
        fillMode: Image.PreserveAspectFit
        height: 100
        layer.enabled: true
        source: "images/color_overlay_layer.png"
        width: 200
        x: 50
        y: 50
        layer.effect: ShaderEffect {
            fragmentShader: "coloroverlay.frag.qsb"
            property color overlayColor: "#ff0080"
            property int blendMode: -1
            property real overlayOpacity: 1
            property var source: null
        }
    }
}
