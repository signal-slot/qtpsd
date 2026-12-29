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
        layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
        opacity: GraphicsInfo.api === GraphicsInfo.Software ? 0.501961 : 1
        source: "images/dissolve_layer.png"
        width: 200
        x: 0
        y: 0
        layer.effect: ShaderEffect {
            fragmentShader: "dissolve.frag.qsb"
            property real dissolveOpacity: 0.501961
            property real texH: height
            property real texW: width
        }
    }
}
