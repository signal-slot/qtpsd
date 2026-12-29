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
    Item {
        height: 142
        width: 142
        x: 29
        y: 29
        Item {
            anchors.fill: parent
            layer.enabled: true
            Rectangle {
                color: "#ffff0080"
                height: 140
                width: 140
                x: 0.999995
                y: 0.999995
            }
            layer.effect: MultiEffect {
                blur: 0.703125
                blurEnabled: true
                blurMax: 64
            }
        }
    }
}
