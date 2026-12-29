import QtQuick

Item {
    height: 200
    width: 200
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        source: "images/background.png"
        width: 200
        x: 0
        y: 0
    }
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        layer.enabled: true
        source: "images/color_overlay_blend.png"
        width: 200
        x: 0
        y: 0
        layer.effect: ShaderEffect {
            fragmentShader: "coloroverlay.frag.qsb"
            property color overlayColor: "#ff0080"
            property int blendMode: 2
            property real overlayOpacity: 0.8
            property var source: null
        }
    }
}
