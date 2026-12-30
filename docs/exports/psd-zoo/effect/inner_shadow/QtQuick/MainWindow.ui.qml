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
        layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
        source: "images/inner_shadow_layer.png"
        width: 200
        x: 50
        y: 50
        layer.effect: ShaderEffect {
            fragmentShader: "innershadow.frag.qsb"
            property color shadowColor: "#000000"
            property int blendMode: 0
            property int isPass: 3
            property real blur: 5
            property real choke: 0
            property real shadowOpacity: 0.75
            property real texH: height
            property real texW: width
            property var image: _is_0_p2_tex
            property var source: null
            property vector2d offset: Qt.vector2d(0, 5)
            ShaderEffect {
                id: _is_0_p2
                anchors.fill: parent
                blending: false
                fragmentShader: "innershadow.frag.qsb"
                property color shadowColor: "#000000"
                property int blendMode: 0
                property int isPass: 2
                property real blur: 5
                property real choke: 0
                property real shadowOpacity: 0.75
                property real texH: height
                property real texW: width
                property var image: parent.source
                property var source: parent.source
                property vector2d offset: Qt.vector2d(0, 5)
            }
            ShaderEffectSource {
                id: _is_0_p2_tex
                anchors.fill: parent
                format: ShaderEffectSource.RGBA32F
                hideSource: true
                sourceItem: _is_0_p2
                textureSize: Qt.size(width, height)
                visible: false
            }
        }
    }
}
