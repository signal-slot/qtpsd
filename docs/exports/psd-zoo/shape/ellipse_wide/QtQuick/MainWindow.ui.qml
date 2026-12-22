import QtQuick
import QtQuick.Shapes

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
    Shape {
        height: 102
        width: 262
        x: 19
        y: 49
        ShapePath {
            fillColor: "#ffff8000"
            fillRule: ShapePath.OddEvenFill
            strokeColor: "transparent"
            strokeWidth: 0
            PathMove {
                x: 261
                y: 51
            }
            PathCubic {
                control1X: 261
                control1Y: 78.6142
                control2X: 202.797
                control2Y: 101
                x: 131
                y: 101
            }
            PathCubic {
                control1X: 59.203
                control1Y: 101
                control2X: 0.999999
                control2Y: 78.6142
                x: 0.999999
                y: 51
            }
            PathCubic {
                control1X: 0.999999
                control1Y: 23.3858
                control2X: 59.203
                control2Y: 1
                x: 131
                y: 1
            }
            PathCubic {
                control1X: 202.797
                control1Y: 1
                control2X: 261
                control2Y: 23.3858
                x: 261
                y: 51
            }
        }
    }
}
