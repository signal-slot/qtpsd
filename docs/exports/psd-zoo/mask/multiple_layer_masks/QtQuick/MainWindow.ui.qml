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
        source: "images/red_masked.png"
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
                height: 90
                source: "images/red_masked_mask.png"
                width: 90
                x: 10
                y: 10
            }
        }
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: _rmask_0
        }
    }
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        layer.enabled: true
        source: "images/blue_masked.png"
        width: 200
        x: 0
        y: 0
        Item {
            id: _rmask_1
            height: 200
            layer.enabled: true
            visible: false
            width: 200
            Image {
                height: 90
                source: "images/blue_masked_mask.png"
                width: 90
                x: 100
                y: 100
            }
        }
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: _rmask_1
        }
    }
}
