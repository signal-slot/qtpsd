import QtQuick

Item {
    height: 300
    width: 400
    Image {
        fillMode: Image.PreserveAspectFit
        height: 300
        source: "images/background.png"
        width: 400
        x: 0
        y: 0
    }
    Text {
        color: "#ff000000"
        font.family: "Roboto"
        font.pixelSize: 14
        height: 261
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "First paragraph with indent. This is a longer text to test paragraph formatting.\n\nSecond paragraph."
        verticalAlignment: Text.AlignBottom
        width: 360
        wrapMode: Text.WordWrap
        x: 20
        y: 19
    }
}
