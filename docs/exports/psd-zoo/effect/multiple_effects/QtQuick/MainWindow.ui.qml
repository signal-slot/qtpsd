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
    Rectangle {
        border.color: "#ffffff00"
        border.width: 2
        color: "transparent"
        height: 104
        layer.enabled: true
        width: 204
        x: 48
        y: 48
        Image {
            fillMode: Image.PreserveAspectFit
            height: 100
            layer.enabled: true
            source: "images/multi_effect.png"
            width: 200
            x: 2
            y: 2
            layer.effect: ShaderEffect {
                fragmentShader: "coloroverlay.frag.qsb"
                property color overlayColor: "#ff8000"
                property int blendMode: -1
                property real overlayOpacity: 0.501961
                property var source: null
            }
        }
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
