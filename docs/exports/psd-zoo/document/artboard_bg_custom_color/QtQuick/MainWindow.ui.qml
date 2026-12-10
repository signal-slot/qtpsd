import QtQuick

Item {
    height: 200
    width: 300
    Item {
        id: artboard
        height: 200
        width: 300
        x: 0
        y: 0
        Rectangle {
            color: "#ff1e3c5a"
            height: 200
            width: 300
            x: 0
            y: 0
        }
        Rectangle {
            color: "#ffffffff"
            height: 200
            width: 300
            x: 0
            y: 0
        }
        Item {
            height: 102
            width: 102
            x: 99
            y: 49
            Rectangle {
                color: "#ffffa000"
                height: 100
                radius: 50
                width: 100
                x: 0.999994
                y: 1
            }
        }
    }
}
