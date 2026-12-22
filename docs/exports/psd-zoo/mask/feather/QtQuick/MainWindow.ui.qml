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
        source: "images/feathered_mask.png"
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
                height: 160
                source: "images/feathered_mask_mask.png"
                width: 160
                x: 20
                y: 20
            }
        }
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: _rmask_0
        }
    }
}
