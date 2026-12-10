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
            GradientStop {
                color: "#ffff0000"
                position: 1
            }
            GradientStop {
                color: "#ffff0000"
                position: 0.99998
            }
            GradientStop {
                color: "#ffff0000"
                position: 0.75001
            }
            GradientStop {
                color: "#ffffc800"
                position: 0.74999
            }
            GradientStop {
                color: "#ffffc800"
                position: 0.50001
            }
            GradientStop {
                color: "#ff00b400"
                position: 0.49999
            }
            GradientStop {
                color: "#ff00b400"
                position: 0.25001
            }
            GradientStop {
                color: "#ff0078ff"
                position: 0.24999
            }
            GradientStop {
                color: "#ff0078ff"
                position: 2e-05
            }
            GradientStop {
                color: "#ff7800c8"
                position: 0
            }
        }
    }
}
