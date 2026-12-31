import QtQuick

Item {
    height: 240
    width: 640
    Item {
        id: 1
        height: 240
        width: 640
        x: 0
        y: 0
        Rectangle {
            color: "#ff012401"
            height: 240
            width: 640
            x: 0
            y: 0
        }
        Text {
            color: "#ffffffff"
            font.family: "Source Han Sans"
            font.hintingPreference: Font.PreferNoHinting
            font.letterSpacing: 5
            font.pixelSize: 50
            font.weight: 500
            height: 81
            horizontalAlignment: Text.AlignHCenter
            renderType: Text.NativeRendering
            style: Text.Raised
            styleColor: "transparent"
            text: "12pt"
            verticalAlignment: Text.AlignTop
            width: 120
            x: 30
            y: 16
        }
        Text {
            color: "#ffffffff"
            font.family: "Source Han Sans"
            font.hintingPreference: Font.PreferNoHinting
            font.letterSpacing: 15
            font.pixelSize: 150
            font.weight: 500
            height: 242
            horizontalAlignment: Text.AlignHCenter
            renderType: Text.NativeRendering
            style: Text.Raised
            styleColor: "transparent"
            text: "150px"
            verticalAlignment: Text.AlignTop
            width: 478
            x: 150
            y: 19
        }
    }
}
