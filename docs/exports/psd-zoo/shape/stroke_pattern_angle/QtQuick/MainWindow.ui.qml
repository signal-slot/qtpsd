import QtQuick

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
        height: 163
        width: 162
        x: 19
        y: 18
        Rectangle {
            border.color: "#ff000000"
            border.width: 20
            color: "#ffffffff"
            height: 160
            radius: 70
            width: 160
            x: 0.999995
            y: 2
        }
    }
}
