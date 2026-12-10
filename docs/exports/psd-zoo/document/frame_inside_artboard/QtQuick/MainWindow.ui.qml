import QtQuick

Item {
    height: 200
    width: 300
    Item {
        id: layout
        height: 200
        width: 300
        x: 0
        y: 0
        Rectangle {
            color: "#ffffffff"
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
            anchors.fill: parent
        }
        Item {
            anchors.fill: parent
        }
    }
}
