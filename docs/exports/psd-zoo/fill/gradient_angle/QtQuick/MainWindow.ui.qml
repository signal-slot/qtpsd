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
    Shape {
        height: 200
        width: 200
        x: 0
        y: 0
        ShapePath {
            strokeColor: "transparent"
            strokeWidth: 0
            fillGradient: ConicalGradient {
                angle: 0
                centerX: 100
                centerY: 100
                GradientStop {
                    color: "#ff008000"
                    position: 0
                }
                GradientStop {
                    color: "#ff028100"
                    position: 0.015873
                }
                GradientStop {
                    color: "#ff048200"
                    position: 0.031746
                }
                GradientStop {
                    color: "#ff078300"
                    position: 0.047619
                }
                GradientStop {
                    color: "#ff0a8500"
                    position: 0.0634921
                }
                GradientStop {
                    color: "#ff0c8600"
                    position: 0.0793651
                }
                GradientStop {
                    color: "#ff0f8800"
                    position: 0.0952381
                }
                GradientStop {
                    color: "#ff138900"
                    position: 0.111111
                }
                GradientStop {
                    color: "#ff168b00"
                    position: 0.126984
                }
                GradientStop {
                    color: "#ff198d00"
                    position: 0.142857
                }
                GradientStop {
                    color: "#ff1d8e00"
                    position: 0.15873
                }
                GradientStop {
                    color: "#ff219000"
                    position: 0.174603
                }
                GradientStop {
                    color: "#ff249200"
                    position: 0.190476
                }
                GradientStop {
                    color: "#ff289400"
                    position: 0.206349
                }
                GradientStop {
                    color: "#ff2c9600"
                    position: 0.222222
                }
                GradientStop {
                    color: "#ff319800"
                    position: 0.238095
                }
                GradientStop {
                    color: "#ff359a00"
                    position: 0.253968
                }
                GradientStop {
                    color: "#ff399d00"
                    position: 0.269841
                }
                GradientStop {
                    color: "#ff3e9f00"
                    position: 0.285714
                }
                GradientStop {
                    color: "#ff42a100"
                    position: 0.301587
                }
                GradientStop {
                    color: "#ff47a300"
                    position: 0.31746
                }
                GradientStop {
                    color: "#ff4ca600"
                    position: 0.333333
                }
                GradientStop {
                    color: "#ff50a800"
                    position: 0.349206
                }
                GradientStop {
                    color: "#ff55aa00"
                    position: 0.365079
                }
                GradientStop {
                    color: "#ff5aad00"
                    position: 0.380952
                }
                GradientStop {
                    color: "#ff5faf00"
                    position: 0.396825
                }
                GradientStop {
                    color: "#ff64b200"
                    position: 0.412698
                }
                GradientStop {
                    color: "#ff69b400"
                    position: 0.428571
                }
                GradientStop {
                    color: "#ff6eb700"
                    position: 0.444444
                }
                GradientStop {
                    color: "#ff73b900"
                    position: 0.460317
                }
                GradientStop {
                    color: "#ff78bc00"
                    position: 0.47619
                }
                GradientStop {
                    color: "#ff7dbe00"
                    position: 0.492063
                }
                GradientStop {
                    color: "#ff82c100"
                    position: 0.507937
                }
                GradientStop {
                    color: "#ff87c300"
                    position: 0.52381
                }
                GradientStop {
                    color: "#ff8cc600"
                    position: 0.539683
                }
                GradientStop {
                    color: "#ff91c800"
                    position: 0.555556
                }
                GradientStop {
                    color: "#ff96cb00"
                    position: 0.571429
                }
                GradientStop {
                    color: "#ff9bcd00"
                    position: 0.587302
                }
                GradientStop {
                    color: "#ffa0d000"
                    position: 0.603175
                }
                GradientStop {
                    color: "#ffa5d200"
                    position: 0.619048
                }
                GradientStop {
                    color: "#ffaad500"
                    position: 0.634921
                }
                GradientStop {
                    color: "#ffafd700"
                    position: 0.650794
                }
                GradientStop {
                    color: "#ffb3d900"
                    position: 0.666667
                }
                GradientStop {
                    color: "#ffb8dc00"
                    position: 0.68254
                }
                GradientStop {
                    color: "#ffbdde00"
                    position: 0.698413
                }
                GradientStop {
                    color: "#ffc1e000"
                    position: 0.714286
                }
                GradientStop {
                    color: "#ffc6e200"
                    position: 0.730159
                }
                GradientStop {
                    color: "#ffcae500"
                    position: 0.746032
                }
                GradientStop {
                    color: "#ffcee700"
                    position: 0.761905
                }
                GradientStop {
                    color: "#ffd3e900"
                    position: 0.777778
                }
                GradientStop {
                    color: "#ffd7eb00"
                    position: 0.793651
                }
                GradientStop {
                    color: "#ffdbed00"
                    position: 0.809524
                }
                GradientStop {
                    color: "#ffdeef00"
                    position: 0.825397
                }
                GradientStop {
                    color: "#ffe2f100"
                    position: 0.84127
                }
                GradientStop {
                    color: "#ffe6f200"
                    position: 0.857143
                }
                GradientStop {
                    color: "#ffe9f400"
                    position: 0.873016
                }
                GradientStop {
                    color: "#ffecf600"
                    position: 0.888889
                }
                GradientStop {
                    color: "#fff0f700"
                    position: 0.904762
                }
                GradientStop {
                    color: "#fff3f900"
                    position: 0.920635
                }
                GradientStop {
                    color: "#fff5fa00"
                    position: 0.936508
                }
                GradientStop {
                    color: "#fff8fc00"
                    position: 0.952381
                }
                GradientStop {
                    color: "#fffbfd00"
                    position: 0.968254
                }
                GradientStop {
                    color: "#fffdfe00"
                    position: 0.984127
                }
                GradientStop {
                    color: "#ffffff00"
                    position: 1
                }
            }
            PathMove {
                x: 0
                y: 0
            }
            PathLine {
                x: 200
                y: 0
            }
            PathLine {
                x: 200
                y: 200
            }
            PathLine {
                x: 0
                y: 200
            }
            PathLine {
                x: 0
                y: 0
            }
        }
    }
}
