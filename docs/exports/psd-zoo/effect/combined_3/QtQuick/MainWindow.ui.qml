import QtQuick
import QtQuick.Effects

Item {
    height: 300
    width: 300
    Item {
        id: _blend_bg_0
        anchors.fill: parent
        layer.enabled: true
        opacity: 0
        visible: true
        Image {
            fillMode: Image.PreserveAspectFit
            height: 300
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
            height: 234
            layer.enabled: true
            source: "images/multi_effects_outer_glow.png"
            width: 234
            x: 33
            y: 33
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
        layer.enabled: true
        source: "images/multi_effects_inner_shadow.png"
        width: 200
        x: 50
        y: 50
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
