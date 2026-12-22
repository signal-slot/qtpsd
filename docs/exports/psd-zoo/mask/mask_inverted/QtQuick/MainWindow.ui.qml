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
        fillMode: Image.PreserveAspectFit
        height: 200
        layer.enabled: true
        source: "images/mask_inverted.png"
        width: 200
        x: 0
        y: 0
        Item {
            id: _rmask_0
            height: 200
            layer.enabled: true
            visible: false
            width: 200
            Image {
                height: 1
                source: "images/mask_inverted_mask.png"
                width: 1
                x: 0
                y: 0
            }
        }
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: _rmask_0
        }
    }
}
