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
        height: 200
        width: 200
        x: 0
        y: 0
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop {
                color: "#ffff0000"
                position: 0
            }
            GradientStop {
                color: "#ffff0000"
                position: 2e-05
            }
            GradientStop {
                color: "#ffff0000"
                position: 0.99998
            }
            GradientStop {
                color: "#ff0000ff"
                position: 1
            }
        }
    }
}
