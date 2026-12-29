import QtQuick

Item {
    height: 200
    width: 400
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        source: "images/background.png"
        width: 400
        x: 0
        y: 0
    }
    Item {
        height: 62
        width: 100
        x: 20
        y: 34
        Row {
            x: 26
            Text {
                color: "#ff000000"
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
                    height: 5.16
                    radius: 2.58
                    width: 5.16
                    x: -24.3847
                    y: parent.baselineOffset + -11.388
                }
            }
        }
        Row {
            x: 26
            y: 28.8
            Text {
                color: "#ff000000"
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
                    height: 5.16
                    radius: 2.58
                    width: 5.16
                    x: -24.3847
                    y: parent.baselineOffset + -11.388
                }
            }
        }
    }
    Item {
        height: 62
        width: 118
        x: 220
        y: 34
        Row {
            x: 37
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "First"
                y: 26 - baselineOffset
                Text {
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 24
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "1."
                    x: -37
                    y: parent.baselineOffset - baselineOffset
                }
            }
        }
        Row {
            x: 37
            y: 28.8
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Second"
                y: 26 - baselineOffset
                Text {
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 24
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "2."
                    x: -37
                    y: parent.baselineOffset - baselineOffset
                }
            }
        }
    }
}
