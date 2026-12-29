import QtQuick

Item {
    height: 200
    width: 300
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        source: "images/background.png"
        width: 300
        x: 0
        y: 0
    }
    Item {
        height: 91
        width: 101
        x: 45
        y: 34
        Row {
            x: 26
            Text {
                color: "#ff000000"
                font.bold: true
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Apples"
                y: 26 - baselineOffset
                Rectangle {
                    antialiasing: true
                    color: "#ff000000"
                    height: 5.88
                    radius: 2.94
                    width: 5.88
                    x: -24.7447
                    y: parent.baselineOffset + -11.748
                }
            }
        }
        Row {
            x: 26
            y: 28.8
            Text {
                color: "#ff000000"
                font.bold: true
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Pears"
                y: 26 - baselineOffset
                Rectangle {
                    antialiasing: true
                    color: "#ff000000"
                    height: 5.88
                    radius: 2.94
                    width: 5.88
                    x: -24.7447
                    y: parent.baselineOffset + -11.748
                }
            }
        }
        Row {
            x: 26
            y: 57.6
            Text {
                color: "#ff000000"
                font.bold: true
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Plums"
                y: 26 - baselineOffset
                Rectangle {
                    antialiasing: true
                    color: "#ff000000"
                    height: 5.88
                    radius: 2.94
                    width: 5.88
                    x: -24.7447
                    y: parent.baselineOffset + -11.748
                }
            }
        }
    }
}
