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
        height: 117
        horizontalAlignment: Text.AlignLeft
        lineHeight: 42
        lineHeightMode: Text.FixedHeight
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Line One\nLine Two\nLine Three"
        verticalAlignment: Text.AlignTop
        width: 111
        x: 50
        y: 55
    }
}
