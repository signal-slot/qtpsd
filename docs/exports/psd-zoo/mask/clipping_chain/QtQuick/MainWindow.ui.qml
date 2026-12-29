import QtQuick
import QtQuick.Effects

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
        id: _clipbase_0
        fillMode: Image.PreserveAspectFit
        height: 120
        source: "images/clip_base.png"
        width: 120
        x: 40
        y: 40
    }
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        layer.enabled: true
        source: "images/clipped_1.png"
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
    Image {
        fillMode: Image.PreserveAspectFit
        height: 100
        layer.enabled: true
        source: "images/clipped_2.png"
        width: 200
        x: 0
        y: 0
        ShaderEffectSource {
            id: _clip_1
            anchors.fill: parent
            sourceItem: _clipbase_0
            sourceRect: Qt.rect(parent.x - _clipbase_0.x, parent.y - _clipbase_0.y, width, height)
            visible: false
        }
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: _clip_1
        }
    }
}
