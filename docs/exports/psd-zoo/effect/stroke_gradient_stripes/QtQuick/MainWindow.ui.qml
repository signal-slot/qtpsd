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
        height: 122
        width: 122
        x: 39
        y: 39
        Rectangle {
            color: "#fff0f0f0"
            height: 120
            width: 120
            x: 0.999998
            y: 0.999998
        }
        Shape {
            height: 122
            width: 122
            x: 0
            y: 0
            ShapePath {
                fillRule: ShapePath.WindingFill
                strokeColor: "transparent"
                strokeWidth: 0
                fillGradient: LinearGradient {
                    x1: 7.10543e-15
                    x2: 122
                    y1: 122
                    y2: 1.42109e-14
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
                PathMove {
                    x: 121
                    y: 0.999998
                }
                PathLine {
                    x: 121
                    y: 121
                }
                PathLine {
                    x: 0.999998
                    y: 121
                }
                PathLine {
                    x: 0.999998
                    y: 0.999998
                }
                PathLine {
                    x: 121
                    y: 0.999998
                }
                PathMove {
                    x: 17
                    y: 0.999998
                }
                PathLine {
                    x: 17
                    y: 121
                }
                PathLine {
                    x: 0.999998
                    y: 121
                }
                PathLine {
                    x: 0.999998
                    y: 105
                }
                PathLine {
                    x: 121
                    y: 105
                }
                PathLine {
                    x: 121
                    y: 121
                }
                PathLine {
                    x: 105
                    y: 121
                }
                PathLine {
                    x: 105
                    y: 0.999998
                }
                PathLine {
                    x: 121
                    y: 0.999998
                }
                PathLine {
                    x: 121
                    y: 17
                }
                PathLine {
                    x: 0.999998
                    y: 17
                }
                PathLine {
                    x: 0.999998
                    y: 0.999998
                }
                PathLine {
                    x: 17
                    y: 0.999998
                }
            }
        }
    }
}
