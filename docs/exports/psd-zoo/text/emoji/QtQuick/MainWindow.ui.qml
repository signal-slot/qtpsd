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
        height: 50
        width: 203
        x: 30
        y: 61
        Row {
            Text {
                color: "#ff000000"
                font.family: "Noto Color Emoji"
                font.pixelSize: 42
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "😀"
                y: 39 - baselineOffset
            }
            Text {
                color: "#ff000000"
                font.family: "Noto Sans"
                font.pixelSize: 36
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: " "
                y: 39 - baselineOffset
            }
            Text {
                color: "#ff000000"
                font.family: "Noto Color Emoji"
                font.pixelSize: 42
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "🚀"
                y: 39 - baselineOffset
            }
            Text {
                color: "#ff000000"
                font.family: "Noto Sans"
                font.pixelSize: 36
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: " "
                y: 39 - baselineOffset
            }
            Text {
                color: "#ff000000"
                font.family: "Noto Color Emoji"
                font.pixelSize: 42
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "❤"
                y: 39 - baselineOffset
            }
            Text {
                color: "#ff000000"
                font.family: "Noto Sans"
                font.pixelSize: 36
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: " "
                y: 39 - baselineOffset
            }
            Text {
                color: "#ff000000"
                font.family: "Noto Color Emoji"
                font.pixelSize: 42
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "🌟"
                y: 39 - baselineOffset
            }
        }
    }
}
