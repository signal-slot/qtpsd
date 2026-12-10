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
        font.pixelSize: 14
        height: 181
        horizontalAlignment: Text.AlignJustify
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "This text is fully justified including the last line of each paragraph."
        verticalAlignment: Text.AlignBottom
        width: 283
        wrapMode: Text.WordWrap
        x: 10
        y: 9
    }
}
