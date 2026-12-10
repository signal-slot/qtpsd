import QtQuick

Item {
    height: 450
    width: 450
    Item {
        id: board1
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
            height: 450
            width: 450
            x: 0
            y: 0
        }
        Item {
            height: 102
            width: 102
            x: 49
            y: 49
            Rectangle {
                color: "#ffe63c3c"
                height: 100
                width: 100
                x: 0.999997
                y: 0.999997
            }
        }
    }
    Item {
        id: board2
        height: 200
        width: 200
        x: 250
        y: 0
        Rectangle {
            color: "#ffffffff"
            height: 200
            width: 200
            x: 0
            y: 0
        }
        Item {
            height: 102
            width: 102
            x: 49
            y: 49
            Rectangle {
                color: "#ff3cb43c"
                height: 100
                width: 100
                x: 1.00001
                y: 0.999997
            }
        }
    }
    Item {
        id: board3
        height: 200
        width: 200
        x: 0
        y: 250
        Rectangle {
            color: "#ffffffff"
            height: 200
            width: 200
            x: 0
            y: 0
        }
        Item {
            height: 102
            width: 102
            x: 49
            y: 49
            Rectangle {
                color: "#ff3c5ae6"
                height: 100
                width: 100
                x: 0.999997
                y: 1.00001
            }
        }
    }
    Item {
        id: board4
        height: 200
        width: 200
        x: 250
        y: 250
        Rectangle {
            color: "#ffffffff"
            height: 200
            width: 200
            x: 0
            y: 0
        }
        Item {
            height: 102
            width: 102
            x: 49
            y: 49
            Rectangle {
                color: "#ffe6be28"
                height: 100
                width: 100
                x: 1.00001
                y: 1.00001
            }
        }
    }
}
