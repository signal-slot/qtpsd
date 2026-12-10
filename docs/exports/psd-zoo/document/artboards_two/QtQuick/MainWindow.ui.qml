import QtQuick

Item {
    height: 200
    width: 500
    Item {
        id: phone
        height: 200
        width: 200
        x: 0
        y: 0
        Rectangle {
            color: "#ffffffff"
            height: 200
            width: 200
            x: 0
            y: 0
        }
        Rectangle {
            color: "#ffffffff"
            height: 200
            width: 500
            x: 0
            y: 0
        }
        Item {
            height: 122
            width: 122
            x: 39
            y: 39
            Rectangle {
                color: "#ffff5050"
                height: 120
                width: 120
                x: 0.999992
                y: 0.999998
            }
        }
    }
    Item {
        id: tablet
        height: 200
        width: 200
        x: 300
        y: 0
        Rectangle {
            color: "#ffffffff"
            height: 200
            width: 200
            x: 0
            y: 0
        }
        Item {
            height: 122
            width: 122
            x: 39
            y: 39
            Rectangle {
                color: "#ff5050ff"
                height: 120
                radius: 60
                width: 120
                x: 1
                y: 0.999998
            }
        }
    }
}
