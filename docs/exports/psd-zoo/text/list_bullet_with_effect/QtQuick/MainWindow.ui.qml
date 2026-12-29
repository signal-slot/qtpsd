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
            x: 26
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Apples"
                y: 26 - baselineOffset
                Rectangle {
                    antialiasing: true
                    color: "#ff000000"
                    height: 5.16
                    radius: 2.58
                    width: 5.16
                    x: -24.3847
                    y: parent.baselineOffset + -11.388
                }
            }
        }
        Row {
            x: 26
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
                Rectangle {
                    antialiasing: true
                    color: "#ff000000"
                    height: 5.16
                    radius: 2.58
                    width: 5.16
                    x: -24.3847
                    y: parent.baselineOffset + -11.388
                }
            }
        }
        Row {
            x: 26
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
                Rectangle {
                    antialiasing: true
                    color: "#ff000000"
                    height: 5.16
                    radius: 2.58
                    width: 5.16
                    x: -24.3847
                    y: parent.baselineOffset + -11.388
                }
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
