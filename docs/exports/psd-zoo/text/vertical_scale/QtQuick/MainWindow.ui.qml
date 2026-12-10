import QtQuick

Item {
    height: 250
    width: 300
    Image {
        fillMode: Image.PreserveAspectFit
        height: 250
        source: "images/background.png"
        width: 300
        x: 0
        y: 0
    }
    Text {
        color: "#ff000000"
        font.family: "Roboto"
        font.pixelSize: 72
        height: 95
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Tall"
        verticalAlignment: Text.AlignBottom
        width: 114
        x: 100
        y: 45
        transform: Scale {
            xScale: 0.5
        }
    }
}
