import QtQuick

Item {
    height: 300
    width: 300
    Image {
        fillMode: Image.PreserveAspectFit
        height: 300
        source: "images/background.png"
        width: 300
        x: 0
        y: 0
    }
    Text {
        color: "#ff000000"
        font.family: "Roboto"
        font.pixelSize: 24
        height: 129
        horizontalAlignment: Text.AlignLeft
        lineHeight: 48
        lineHeightMode: Text.FixedHeight
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Line A\nLine B\nLine C"
        verticalAlignment: Text.AlignTop
        width: 66
        x: 30
        y: 35
    }
}
