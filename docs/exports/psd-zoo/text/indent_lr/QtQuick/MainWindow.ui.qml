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
        font.pixelSize: 12
        height: 181
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "This paragraph has left and right indentation applied for testing margin parameters."
        verticalAlignment: Text.AlignBottom
        width: 281
        wrapMode: Text.WordWrap
        x: 10
        y: 9
    }
}
