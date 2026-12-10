import QtQuick

Item {
    height: 300
    width: 700
    Item {
        id: small
        height: 100
        width: 100
        x: 0
        y: 0
        Rectangle {
            color: "#ffffffff"
            height: 100
            width: 100
            x: 0
            y: 0
        }
        Rectangle {
            color: "#ffffffff"
            height: 300
            width: 700
            x: 0
            y: 0
        }
    }
    Item {
        id: medium
        height: 200
        width: 200
        x: 150
        y: 0
        Rectangle {
            color: "#ffffffff"
            height: 200
            width: 200
            x: 0
            y: 0
        }
    }
    Item {
        id: large
        height: 300
        width: 300
        x: 400
        y: 0
        Rectangle {
            color: "#ffffffff"
            height: 300
            width: 300
            x: 0
            y: 0
        }
    }
}
