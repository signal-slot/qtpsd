import QtQuick
import QtQuick.Effects

Item {
    height: 200
    width: 200
    Image {
        id: _clipbase_0
        fillMode: Image.PreserveAspectFit
        height: 100
        source: "images/base_layer.png"
        width: 100
        x: 50
        y: 50
    }
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        layer.enabled: true
        source: "images/clipped_layer.png"
        width: 200
        x: 0
        y: 0
        ShaderEffectSource {
            id: _clip_0
            anchors.fill: parent
            sourceItem: _clipbase_0
            sourceRect: Qt.rect(parent.x - _clipbase_0.x, parent.y - _clipbase_0.y, width, height)
            visible: false
        }
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: _clip_0
        }
    }
}
