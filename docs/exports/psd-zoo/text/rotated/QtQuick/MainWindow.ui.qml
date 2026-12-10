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
        font.bold: true
        font.family: "Roboto"
        font.pixelSize: 30
        height: 41
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        rotation: 45
        style: Text.Raised
        styleColor: "transparent"
        text: "Rotated"
        transformOrigin: Item.TopLeft
        verticalAlignment: Text.AlignTop
        width: 106
        x: 112
        y: 87
        transform: Translate {
            x: -0.107
            y: 0.469
        }
    }
}
