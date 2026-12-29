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
        height: 150
        layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
        source: "images/inner_glow_layer.png"
        width: 200
        x: 50
        y: 25
        layer.effect: ShaderEffect {
            fragmentShader: "innerglow.frag.qsb"
            property color glowColor: "#ffffff"
            property int blendMode: 1
            property int igPass: 1
            property real center: 0
            property real choke: 0
            property real glowOpacity: 0.75
            property real size: 10
            property real texH: height
            property real texW: width
            property var image: _ig_0_h_tex
            property var source: null
            ShaderEffect {
                id: _ig_0_h
                anchors.fill: parent
                blending: false
                fragmentShader: "innerglow.frag.qsb"
                property color glowColor: "#ffffff"
                property int blendMode: 1
                property int igPass: 0
                property real center: 0
                property real choke: 0
                property real glowOpacity: 0.75
                property real size: 10
                property real texH: height
                property real texW: width
                property var image: parent.source
                property var source: parent.source
            }
            ShaderEffectSource {
                id: _ig_0_h_tex
                anchors.fill: parent
                format: ShaderEffectSource.RGBA32F
                hideSource: true
                sourceItem: _ig_0_h
                textureSize: Qt.size(width, height)
                visible: false
            }
        }
    }
}
