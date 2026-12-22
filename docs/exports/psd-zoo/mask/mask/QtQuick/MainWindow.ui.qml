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
        source: "images/masked_layer.png"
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
                height: 100
                source: "images/masked_layer_mask.png"
                width: 100
                x: 50
                y: 50
            }
        }
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: _rmask_0
        }
    }
}
