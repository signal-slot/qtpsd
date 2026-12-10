import QtQuick

Item {
    height: 200
    width: 200
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        source: "images/background.png"
        width: 200
        x: 0
        y: 0
    }
    Text {
        color: "#ff000000"
        font.family: "Roboto"
        font.pixelSize: 8
        height: 10
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Tiny text at 8pt"
        verticalAlignment: Text.AlignBottom
        width: 53
        x: 10
        y: 42
    }
}
