import QtQuick

Item {
    height: 200
    width: 300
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
            width: 300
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
            height: 124
            layer.enabled: true
            source: "images/outer_glow_layer_outer_glow.png"
            width: 174
            x: 63
            y: 38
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
        height: 100
        source: "images/outer_glow_layer.png"
        width: 150
        x: 75
        y: 50
    }
}
