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
        font.family: "Roboto"
        font.letterSpacing: 0.75
        font.pixelSize: 30
        height: 39
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Outline
        styleColor: "#30000000"
        text: "Faux Bold"
        verticalAlignment: Text.AlignBottom
        width: 139
        x: 20
        y: 69
    }
}
