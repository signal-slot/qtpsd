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
        width: 114
        x: 45
        y: 34
        Row {
            x: 39
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Apples"
                y: 26 - baselineOffset
                Text {
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 24
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "A."
                    x: -39
                    y: parent.baselineOffset - baselineOffset
                }
            }
        }
        Row {
            x: 39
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
                Text {
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 24
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "B."
                    x: -39
                    y: parent.baselineOffset - baselineOffset
                }
            }
        }
        Row {
            x: 39
            y: 57.6
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Plums"
                y: 26 - baselineOffset
                Text {
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 24
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "C."
                    x: -39
                    y: parent.baselineOffset - baselineOffset
                }
            }
        }
    }
}
