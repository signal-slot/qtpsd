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
    Text {
        color: "#ff000000"
        font.bold: true
        font.family: "Roboto"
        font.letterSpacing: 0.9
        font.pixelSize: 36
        height: 48
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Outline
        styleColor: "#30000000"
        text: "Bold"
        verticalAlignment: Text.AlignBottom
        width: 77
        x: 50
        y: 62
    }
}
