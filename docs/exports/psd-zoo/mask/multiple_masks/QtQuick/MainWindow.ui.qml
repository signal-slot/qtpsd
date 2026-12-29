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
        clip: true
        height: 100
        width: 100
        x: 50
        y: 50
        Item {
            height: 162
            width: 162
            x: -31
            y: -31
            Rectangle {
                color: "#ffff0000"
                height: 160
                width: 160
                x: 1
                y: 1
            }
        }
    }
}
