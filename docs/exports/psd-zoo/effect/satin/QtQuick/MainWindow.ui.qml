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
        source: "images/satin.png"
        width: 200
        x: 0
        y: 0
        layer.effect: Item {
            id: _satin_0
            property real satinAngle: 19
            property real satinDistance: 11
            property real satinSize: 14
            property var source: null
            ShaderEffect {
                id: _satin_0_p0
                anchors.fill: parent
                blending: false
                fragmentShader: "satin.frag.qsb"
                property color satinColor: "#000000"
                property int blendMode: 0
                property int radius: 7
                property int satinPass: 0
                property real invert: 1
                property real satinOpacity: 0.5
                property var field: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
                property var source: _satin_0.source
                property vector2d dir: Qt.vector2d(1 / width, 0)
                property vector2d offset: Qt.vector2d(10 * 1 / width, -4 * 1 / height)
            }
            ShaderEffectSource {
                id: _satin_0_p0_tex
                anchors.fill: parent
                format: ShaderEffectSource.RGBA16F
                hideSource: true
                sourceItem: _satin_0_p0
                visible: false
            }
            ShaderEffect {
                id: _satin_0_p1
                anchors.fill: parent
                blending: false
                fragmentShader: "satin.frag.qsb"
                property color satinColor: "#000000"
                property int blendMode: 0
                property int radius: 7
                property int satinPass: 1
                property real invert: 1
                property real satinOpacity: 0.5
                property var field: _satin_0_p0_tex
                property var source: _satin_0.source
                property vector2d dir: Qt.vector2d(0, 1 / height)
                property vector2d offset: Qt.vector2d(10 * 1 / width, -4 * 1 / height)
            }
            ShaderEffectSource {
                id: _satin_0_p1_tex
                anchors.fill: parent
                format: ShaderEffectSource.RGBA16F
                hideSource: true
                sourceItem: _satin_0_p1
                visible: false
            }
            ShaderEffect {
                id: _satin_0_p2
                anchors.fill: parent
                blending: false
                fragmentShader: "satin.frag.qsb"
                property color satinColor: "#000000"
                property int blendMode: 0
                property int radius: 7
                property int satinPass: 2
                property real invert: 1
                property real satinOpacity: 0.5
                property var field: _satin_0_p1_tex
                property var source: _satin_0.source
                property vector2d dir: Qt.vector2d(1 / width, 0)
                property vector2d offset: Qt.vector2d(10 * 1 / width, -4 * 1 / height)
            }
            ShaderEffectSource {
                id: _satin_0_p2_tex
                anchors.fill: parent
                format: ShaderEffectSource.RGBA16F
                hideSource: true
                sourceItem: _satin_0_p2
                visible: false
            }
            ShaderEffect {
                id: _satin_0_p3
                anchors.fill: parent
                fragmentShader: "satin.frag.qsb"
                property color satinColor: "#000000"
                property int blendMode: 0
                property int radius: 7
                property int satinPass: 3
                property real invert: 1
                property real satinOpacity: 0.5
                property var field: _satin_0_p2_tex
                property var source: _satin_0.source
                property vector2d dir: Qt.vector2d(0, 1 / height)
                property vector2d offset: Qt.vector2d(10 * 1 / width, -4 * 1 / height)
            }
        }
    }
}
