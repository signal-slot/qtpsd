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
        height: 142
        width: 142
        x: 29
        y: 29
        gradient: Gradient {
            GradientStop {
                color: "#ffff0000"
                position: 1
            }
            GradientStop {
                color: "#ff0000ff"
                position: 0
            }
        }
    }
}
