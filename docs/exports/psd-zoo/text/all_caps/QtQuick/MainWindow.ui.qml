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
        font.capitalization: Font.AllUppercase
        font.family: "Roboto"
        font.features: ({ "cpsp": 1 })
        font.pixelSize: 36
        height: 48
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "all caps"
        verticalAlignment: Text.AlignBottom
        width: 171
        x: 30
        y: 62
    }
}
