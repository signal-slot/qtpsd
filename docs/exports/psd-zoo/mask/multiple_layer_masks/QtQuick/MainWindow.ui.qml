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
        height: 90
        width: 90
        x: 10
        y: 10
        Image {
            fillMode: Image.PreserveAspectFit
            height: 200
            source: "images/red_masked.png"
            width: 200
            x: -10
            y: -10
        }
    }
    Item {
        clip: true
        height: 90
        width: 90
        x: 100
        y: 100
        Image {
            fillMode: Image.PreserveAspectFit
            height: 200
            source: "images/blue_masked.png"
            width: 200
            x: -100
            y: -100
        }
    }
}
