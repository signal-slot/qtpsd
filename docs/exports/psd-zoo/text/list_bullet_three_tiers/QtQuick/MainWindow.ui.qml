import QtQuick

Item {
    height: 220
    width: 300
    Image {
        fillMode: Image.PreserveAspectFit
        height: 220
        source: "images/background.png"
        width: 300
        x: 0
        y: 0
    }
    Item {
        height: 123
        width: 136
        x: 30
        y: 23
        Row {
            x: 25
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Food"
                y: 21 - baselineOffset
                Rectangle {
                    antialiasing: true
                    color: "#ff000000"
                    height: 4.3
                    radius: 2.15
                    width: 4.3
                    x: -23.65
                    y: parent.baselineOffset + -9.49
                }
            }
        }
        Row {
            x: 50
            y: 24
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Fruit"
                y: 21 - baselineOffset
                Rectangle {
                    antialiasing: true
                    color: "#ff000000"
                    height: 4.3
                    width: 4.3
                    x: -23.65
                    y: parent.baselineOffset + -8.15
                }
            }
        }
        Row {
            x: 75
            y: 48
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Apples"
                y: 21 - baselineOffset
                Rectangle {
                    antialiasing: true
                    border.color: "#ff000000"
                    border.width: 0.9
                    color: "transparent"
                    height: 5.2
                    radius: 2.6
                    width: 5.2
                    x: -24.1
                    y: parent.baselineOffset + -9.1
                }
            }
        }
        Row {
            x: 75
            y: 72
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Pears"
                y: 21 - baselineOffset
                Rectangle {
                    antialiasing: true
                    border.color: "#ff000000"
                    border.width: 0.9
                    color: "transparent"
                    height: 5.2
                    radius: 2.6
                    width: 5.2
                    x: -24.1
                    y: parent.baselineOffset + -9.1
                }
            }
        }
        Row {
            x: 50
            y: 96
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Bread"
                y: 21 - baselineOffset
                Rectangle {
                    antialiasing: true
                    color: "#ff000000"
                    height: 4.3
                    width: 4.3
                    x: -23.65
                    y: parent.baselineOffset + -8.15
                }
            }
        }
    }
}
