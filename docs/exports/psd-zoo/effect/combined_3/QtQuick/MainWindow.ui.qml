import QtQuick
import QtQuick.Effects

Item {
    height: 300
    width: 300
    Image {
        fillMode: Image.PreserveAspectFit
        height: 300
        source: "images/background.png"
        width: 300
        x: 0
        y: 0
    }
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
        source: "images/multi_effects.png"
        width: 200
        x: 50
        y: 50
        layer.effect: ShaderEffect {
            fragmentShader: "innershadow.frag.qsb"
            layer.enabled: true
            property color shadowColor: "#000000"
            property int blendMode: 0
            property int isPass: 3
            property real blur: 5
            property real choke: 0
            property real shadowOpacity: 0.5
            property real texH: height
            property real texW: width
            property var image: _is_0_p2_tex
            property var source: null
            property vector2d offset: Qt.vector2d(0, 3)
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
                property real shadowOpacity: 0.5
                property real texH: height
                property real texW: width
                property var image: parent.source
                property var source: parent.source
                property vector2d offset: Qt.vector2d(0, 3)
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
            layer.effect: MultiEffect {
                blurMax: 64
                shadowBlur: 0.3125
                shadowColor: "#bf000000"
                shadowEnabled: true
                shadowHorizontalOffset: 3.06162e-16
                shadowOpacity: 1
                shadowVerticalOffset: 5
            }
        }
    }
}
