import QtQuick

Item {
    height: 400
    width: 200
    Image {
        fillMode: Image.PreserveAspectFit
        height: 400
        source: "images/background.png"
        width: 200
        x: 0
        y: 0
    }
    Text {
        color: "#ff000000"
        font.family: "Roboto"
        font.pixelSize: 24
        height: 33
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        rotation: 90
        style: Text.Raised
        styleColor: "transparent"
        text: "Vertical"
        transformOrigin: Item.TopLeft
        verticalAlignment: Text.AlignTop
        width: 81
        x: 117
        y: 50
        transform: Translate {
            x: -0.5
            y: 0
        }
    }
}
