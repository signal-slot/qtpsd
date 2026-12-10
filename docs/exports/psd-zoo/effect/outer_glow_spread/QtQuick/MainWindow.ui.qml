import QtQuick

Item {
    height: 200
    width: 200
    Item {
        id: _blend_bg_0
        anchors.fill: parent
        layer.enabled: true
        opacity: 0
        visible: true
        Image {
            fillMode: Image.PreserveAspectFit
            height: 200
            source: "images/background.png"
            width: 200
            x: 0
            y: 0
        }
    }
    Item {
        id: _blend_fg_0
        anchors.fill: parent
        layer.enabled: true
        opacity: 0
        visible: true
        Image {
            fillMode: Image.PreserveAspectFit
            height: 244
            layer.enabled: true
            source: "images/glow_spread_outer_glow.png"
            width: 244
            x: -22
            y: -22
        }
    }
    ShaderEffect {
        anchors.fill: parent
        fragmentShader: "blend.frag.qsb"
        property int blendMode: 1
        property var background: _blend_bg_0
        property var source: _blend_fg_0
    }
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        source: "images/glow_spread.png"
        width: 200
        x: 0
        y: 0
    }
}
