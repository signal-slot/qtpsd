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
    Rectangle {
        height: 122
        width: 162
        x: 19
        y: 39
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop {
                color: "#ff0050c8"
                position: 0
            }
            GradientStop {
                color: "#ff0050c8"
                position: 2e-05
            }
            GradientStop {
                color: "#ff0050c8"
                position: 0.49999
            }
            GradientStop {
                color: "#ffffffff"
                position: 0.50001
            }
            GradientStop {
                color: "#ffffffff"
                position: 0.99998
            }
            GradientStop {
                color: "#ffdc0000"
                position: 1
            }
        }
    }
}
