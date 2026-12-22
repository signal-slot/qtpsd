import QtQuick
import QtQuick.Shapes

Item {
    height: 300
    width: 200
    Image {
        fillMode: Image.PreserveAspectFit
        height: 300
        source: "images/background.png"
        width: 200
        x: 0
        y: 0
    }
    Shape {
        height: 262
        width: 102
        x: 49
        y: 19
        ShapePath {
            fillColor: "#ff00c880"
            fillRule: ShapePath.OddEvenFill
            strokeColor: "transparent"
            strokeWidth: 0
            PathMove {
                x: 101
                y: 131
            }
            PathCubic {
                control1X: 101
                control1Y: 202.797
                control2X: 78.6142
                control2Y: 261
                x: 51
                y: 261
            }
            PathCubic {
                control1X: 23.3858
                control1Y: 261
                control2X: 1
                control2Y: 202.797
                x: 1
                y: 131
            }
            PathCubic {
                control1X: 1
                control1Y: 59.203
                control2X: 23.3858
                control2Y: 0.999999
                x: 51
                y: 0.999999
            }
            PathCubic {
                control1X: 78.6142
                control1Y: 0.999999
                control2X: 101
                control2Y: 59.203
                x: 101
                y: 131
            }
        }
    }
}
