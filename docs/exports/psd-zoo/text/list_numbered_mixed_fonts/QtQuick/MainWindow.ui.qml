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
        width: 120
        x: 45
        y: 34
        Row {
            x: 38
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Regular"
                y: 26 - baselineOffset
                Text {
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 24
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "1."
                    x: -38
                    y: parent.baselineOffset - baselineOffset
                }
            }
        }
        Row {
            x: 38
            y: 28.8
            Text {
                color: "#ff000000"
                font.bold: true
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Bold"
                y: 26 - baselineOffset
                Text {
                    color: "#ff000000"
                    font.bold: true
                    font.family: "Roboto"
                    font.pixelSize: 24
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "2."
                    x: -38
                    y: parent.baselineOffset - baselineOffset
                }
            }
        }
        Row {
            x: 38
            y: 57.6
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.italic: true
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Italic"
                y: 26 - baselineOffset
                Text {
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.italic: true
                    font.pixelSize: 24
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "3."
                    x: -38
                    y: parent.baselineOffset - baselineOffset
                }
            }
        }
    }
}
