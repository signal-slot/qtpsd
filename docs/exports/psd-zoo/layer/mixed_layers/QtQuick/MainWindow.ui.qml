import QtQuick

Item {
    height: 300
    width: 300
    Rectangle {
        color: "#ffc8c8c8"
        height: 300
        width: 300
        x: 0
        y: 0
    }
    Text {
        color: "#ff000080"
        font.family: "Roboto"
        font.pixelSize: 24
        height: 32
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Foreground Text"
        verticalAlignment: Text.AlignBottom
        width: 174
        x: 50
        y: 125
    }
}
