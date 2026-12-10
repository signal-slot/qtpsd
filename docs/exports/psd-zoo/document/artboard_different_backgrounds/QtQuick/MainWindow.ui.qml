import QtQuick

Item {
    height: 200
    width: 500
    Item {
        id: dark
        height: 200
        width: 200
        x: 0
        y: 0
        Rectangle {
            color: "#ff000000"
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
    }
    Item {
        id: clear
        height: 200
        width: 200
        x: 300
        y: 0
    }
}
