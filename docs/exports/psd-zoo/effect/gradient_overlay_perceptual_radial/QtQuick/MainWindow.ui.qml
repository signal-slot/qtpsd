import QtQuick
import QtQuick.Shapes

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
    Item {
        height: 142
        width: 142
        x: 29
        y: 29
        Shape {
            height: 140
            width: 140
            x: 0.999995
            y: 0.999995
            ShapePath {
                strokeColor: "transparent"
                strokeWidth: 0
                fillGradient: RadialGradient {
                    centerRadius: 71
                    centerX: 71
                    centerY: 71
                    focalRadius: 0
                    focalX: 71
                    focalY: 71
                    GradientStop {
                        color: "#ffff0000"
                        position: 0
                    }
                    GradientStop {
                        color: "#ff0000ff"
                        position: 1
                    }
                }
                PathSvg {
                    path: "M 70 0 L 70 0 Q 140 0 140 70 L 140 70 Q 140 140 70 140 L 70 140 Q 0 140 0 70 L 0 70 Q 0 0 70 0 Z"
                }
            }
        }
    }
}
