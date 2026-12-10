import QtQuick

Item {
    height: 400
    width: 300
    Image {
        fillMode: Image.PreserveAspectFit
        height: 400
        source: "images/background.png"
        width: 300
        x: 0
        y: 0
    }
    Item {
        height: 291
        width: 113
        x: 30
        y: 11
        Row {
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Item 1"
                y: 21 - baselineOffset
            }
        }
        Row {
            y: 24
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Item 2"
                y: 21 - baselineOffset
            }
        }
        Row {
            y: 48
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Item 3"
                y: 21 - baselineOffset
            }
        }
        Row {
            y: 72
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Item 4"
                y: 21 - baselineOffset
            }
        }
        Row {
            y: 96
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Item 5"
                y: 21 - baselineOffset
            }
        }
        Row {
            y: 120
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Item 6"
                y: 21 - baselineOffset
            }
        }
        Row {
            y: 144
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Item 7"
                y: 21 - baselineOffset
            }
        }
        Row {
            y: 168
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Item 8"
                y: 21 - baselineOffset
            }
        }
        Row {
            y: 192
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Item 9"
                y: 21 - baselineOffset
            }
        }
        Row {
            y: 216
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Item 10"
                y: 21 - baselineOffset
            }
        }
        Row {
            y: 240
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Item 11"
                y: 21 - baselineOffset
            }
        }
        Row {
            y: 264
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Item 12"
                y: 21 - baselineOffset
            }
        }
    }
}
