import QtQuick

Item {
    height: 240
    width: 320
    Item {
        id: 1
        height: 240
        width: 320
        x: 0
        y: 0
        Rectangle {
            color: "#fff7e790"
            height: 240
            width: 320
            x: 0
            y: 0
        }
        Text {
            color: "#ff000000"
            font.family: "Source Han Sans"
            font.hintingPreference: Font.PreferNoHinting
            font.letterSpacing: 3
            font.pixelSize: 30
            font.weight: 500
            height: 49
            horizontalAlignment: Text.AlignHCenter
            renderType: Text.NativeRendering
            style: Text.Raised
            styleColor: "transparent"
            text: "Example1"
            verticalAlignment: Text.AlignTop
            width: 160
            x: 50
            y: 71
        }
    }
}
