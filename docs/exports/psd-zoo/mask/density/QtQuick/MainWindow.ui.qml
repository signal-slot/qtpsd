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
        source: "images/density_mask.png"
        width: 200
        x: 0
        y: 0
        Item {
            id: _rmask_0
            height: 200
            layer.enabled: true
            visible: false
            width: 200
            Rectangle {
                color: "#7f000000"
                height: 30
                width: 200
                x: 0
                y: 0
            }
            Rectangle {
                color: "#7f000000"
                height: 30
                width: 200
                x: 0
                y: 170
            }
            Rectangle {
                color: "#7f000000"
                height: 140
                width: 30
                x: 0
                y: 30
            }
            Rectangle {
                color: "#7f000000"
                height: 140
                width: 30
                x: 170
                y: 30
            }
            Image {
                height: 140
                source: "images/density_mask_mask.png"
                width: 140
                x: 30
                y: 30
            }
        }
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: _rmask_0
        }
    }
}
