import QtQuick

Item {
    height: 600
    width: 600
    Image {
        fillMode: Image.PreserveAspectFit
        height: 600
        source: "images/background.png"
        width: 600
        x: 0
        y: 0
    }
    Text {
        color: "#ff000000"
        font.family: "Roboto"
        font.pixelSize: 50
        height: 66
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "300 DPI"
        verticalAlignment: Text.AlignBottom
        width: 175
        x: 50
        y: 48
    }
}
