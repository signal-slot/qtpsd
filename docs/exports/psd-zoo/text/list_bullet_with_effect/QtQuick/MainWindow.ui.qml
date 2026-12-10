import QtQuick
import QtQuick.Effects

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
    Item {
        height: 91
        layer.enabled: true
        width: 100
        x: 45
        y: 34
        Row {
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Apples"
                y: 26 - baselineOffset
            }
        }
        Row {
            y: 28.8
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Pears"
                y: 26 - baselineOffset
            }
        }
        Row {
            y: 57.6
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Plums"
                y: 26 - baselineOffset
            }
        }
        layer.effect: MultiEffect {
            blurMax: 64
            shadowBlur: 0.09375
            shadowColor: "#99000000"
            shadowEnabled: true
            shadowHorizontalOffset: 1.5
            shadowOpacity: 1
            shadowVerticalOffset: 2.59808
        }
    }
}
