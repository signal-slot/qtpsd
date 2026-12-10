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
        font.pixelSize: 14
        height: 161
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Internationalization implementation characterization extraordinarily"
        verticalAlignment: Text.AlignBottom
        width: 160
        wrapMode: Text.WordWrap
        x: 20
        y: 19
    }
}
