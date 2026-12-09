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
    Text {
        color: "#ffc83232"
        font.bold: true
        font.family: "Roboto"
        font.pixelSize: 48
        height: 63
        horizontalAlignment: Text.AlignLeft
        layer.enabled: true
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "STYLED"
        verticalAlignment: Text.AlignBottom
        width: 173
        x: 20
        y: 90
        layer.effect: MultiEffect {
            blurMax: 64
            shadowBlur: 0.15625
            shadowColor: "#bf000000"
            shadowEnabled: true
            shadowHorizontalOffset: 3.06162e-16
            shadowOpacity: 1
            shadowVerticalOffset: 5
        }
    }
}
