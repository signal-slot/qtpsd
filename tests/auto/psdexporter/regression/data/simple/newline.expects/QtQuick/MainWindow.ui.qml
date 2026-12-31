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
            color: "#ff012401"
            height: 240
            width: 320
            x: 0
            y: 0
        }
        Text {
            anchors.fill: parent
            color: "#ffeac3c3"
            font.family: "Source Han Sans"
            font.hintingPreference: Font.PreferNoHinting
            font.letterSpacing: 5
            font.pixelSize: 50
            font.weight: 500
            horizontalAlignment: Text.AlignHCenter
            renderType: Text.NativeRendering
            style: Text.Raised
            styleColor: "transparent"
            text: ""
            verticalAlignment: Text.AlignTop
        }
        Text {
            color: "#ffeac3c3"
            font.family: "Source Han Sans"
            font.hintingPreference: Font.PreferNoHinting
            font.letterSpacing: 3
            font.pixelSize: 30
            font.weight: 500
            height: 102
            horizontalAlignment: Text.AlignHCenter
            lineHeight: 52.5
            lineHeightMode: Text.FixedHeight
            renderType: Text.NativeRendering
            style: Text.Raised
            styleColor: "transparent"
            text: "文字列中に\n改行"
            verticalAlignment: Text.AlignTop
            width: 160
            x: 2
            y: 1
        }
        Item {
            height: 102
            width: 144
            x: 169
            y: 1
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                Text {
                    color: "#ffeac3c3"
                    font.family: "Koz Go Pr6N"
                    font.hintingPreference: Font.PreferNoHinting
                    font.letterSpacing: 3
                    font.pixelSize: 30
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "文字列"
                    y: 35 - baselineOffset
                }
                Text {
                    color: "#ffeac3c3"
                    font.family: "Koz Go Pr6N"
                    font.hintingPreference: Font.PreferNoHinting
                    font.letterSpacing: 1.6
                    font.pixelSize: 16
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "中"
                    y: 35 - baselineOffset
                }
                Text {
                    color: "#ffeac3c3"
                    font.family: "Koz Go Pr6N"
                    font.hintingPreference: Font.PreferNoHinting
                    font.letterSpacing: 3
                    font.pixelSize: 30
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "に"
                    y: 35 - baselineOffset
                }
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                y: 53
                Text {
                    color: "#ffeac3c3"
                    font.family: "Koz Go Pr6N"
                    font.hintingPreference: Font.PreferNoHinting
                    font.letterSpacing: 3
                    font.pixelSize: 30
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "別"
                    y: 35 - baselineOffset
                }
                Text {
                    color: "#ffeac3c3"
                    font.family: "Source Han Sans"
                    font.hintingPreference: Font.PreferNoHinting
                    font.letterSpacing: 1.8
                    font.pixelSize: 18
                    font.weight: 500
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "フォント"
                    y: 35 - baselineOffset
                }
            }
        }
        Text {
            color: "#ffeac3c3"
            font.family: "Koz Go Pr6N"
            font.hintingPreference: Font.PreferNoHinting
            font.letterSpacing: 3
            font.pixelSize: 30
            height: 102
            horizontalAlignment: Text.AlignHCenter
            lineHeight: 52.5
            lineHeightMode: Text.FixedHeight
            renderType: Text.NativeRendering
            style: Text.Raised
            styleColor: "transparent"
            text: "Shift\n+改行"
            verticalAlignment: Text.AlignTop
            width: 86
            x: 25
            y: 101
        }
        Text {
            color: "#ffeac3c3"
            font.family: "Koz Go Pr6N"
            font.hintingPreference: Font.PreferNoHinting
            font.letterSpacing: 2.39063
            font.pixelSize: 24
            height: 115
            horizontalAlignment: Text.AlignHCenter
            lineHeight: 42
            lineHeightMode: Text.FixedHeight
            renderType: Text.NativeRendering
            style: Text.Raised
            styleColor: "transparent"
            text: "段落テキストは折り返される"
            verticalAlignment: Text.AlignTop
            width: 158
            wrapMode: Text.WordWrap
            x: 160
            y: 102
        }
    }
}
