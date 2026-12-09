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
    Image {
        fillMode: Image.PreserveAspectFit
        height: 100
        layer.enabled: true
        source: "images/drop_shadow_layer.png"
        width: 200
        x: 50
        y: 50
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
