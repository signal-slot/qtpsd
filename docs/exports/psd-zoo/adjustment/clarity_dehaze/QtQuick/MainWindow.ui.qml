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
            fillGradient: RadialGradient {
                centerRadius: 100
                centerX: 100
                centerY: 100
                focalRadius: 0
                focalX: 100
                focalY: 100
                GradientStop {
                    color: "#ffe6e6e6"
                    position: 0
                }
                GradientStop {
                    color: "#ffe4e4e4"
                    position: 0.015873
                }
                GradientStop {
                    color: "#ffe3e3e3"
                    position: 0.031746
                }
                GradientStop {
                    color: "#ffe1e1e1"
                    position: 0.047619
                }
                GradientStop {
                    color: "#ffdfdfdf"
                    position: 0.0634921
                }
                GradientStop {
                    color: "#ffdddddd"
                    position: 0.0793651
                }
                GradientStop {
                    color: "#ffdbdbdb"
                    position: 0.0952381
                }
                GradientStop {
                    color: "#ffd8d8d8"
                    position: 0.111111
                }
                GradientStop {
                    color: "#ffd6d6d6"
                    position: 0.126984
                }
                GradientStop {
                    color: "#ffd3d3d3"
                    position: 0.142857
                }
                GradientStop {
                    color: "#ffd1d1d1"
                    position: 0.15873
                }
                GradientStop {
                    color: "#ffcecece"
                    position: 0.174603
                }
                GradientStop {
                    color: "#ffcbcbcb"
                    position: 0.190476
                }
                GradientStop {
                    color: "#ffc8c8c8"
                    position: 0.206349
                }
                GradientStop {
                    color: "#ffc5c5c5"
                    position: 0.222222
                }
                GradientStop {
                    color: "#ffc2c2c2"
                    position: 0.238095
                }
                GradientStop {
                    color: "#ffbfbfbf"
                    position: 0.253968
                }
                GradientStop {
                    color: "#ffbbbbbb"
                    position: 0.269841
                }
                GradientStop {
                    color: "#ffb8b8b8"
                    position: 0.285714
                }
                GradientStop {
                    color: "#ffb5b5b5"
                    position: 0.301587
                }
                GradientStop {
                    color: "#ffb1b1b1"
                    position: 0.31746
                }
                GradientStop {
                    color: "#ffaeaeae"
                    position: 0.333333
                }
                GradientStop {
                    color: "#ffaaaaaa"
                    position: 0.349206
                }
                GradientStop {
                    color: "#ffa7a7a7"
                    position: 0.365079
                }
                GradientStop {
                    color: "#ffa3a3a3"
                    position: 0.380952
                }
                GradientStop {
                    color: "#ff9f9f9f"
                    position: 0.396825
                }
                GradientStop {
                    color: "#ff9c9c9c"
                    position: 0.412698
                }
                GradientStop {
                    color: "#ff989898"
                    position: 0.428571
                }
                GradientStop {
                    color: "#ff949494"
                    position: 0.444444
                }
                GradientStop {
                    color: "#ff909090"
                    position: 0.460317
                }
                GradientStop {
                    color: "#ff8d8d8d"
                    position: 0.47619
                }
                GradientStop {
                    color: "#ff898989"
                    position: 0.492063
                }
                GradientStop {
                    color: "#ff858585"
                    position: 0.507937
                }
                GradientStop {
                    color: "#ff818181"
                    position: 0.52381
                }
                GradientStop {
                    color: "#ff7e7e7e"
                    position: 0.539683
                }
                GradientStop {
                    color: "#ff7a7a7a"
                    position: 0.555556
                }
                GradientStop {
                    color: "#ff767676"
                    position: 0.571429
                }
                GradientStop {
                    color: "#ff727272"
                    position: 0.587302
                }
                GradientStop {
                    color: "#ff6f6f6f"
                    position: 0.603175
                }
                GradientStop {
                    color: "#ff6b6b6b"
                    position: 0.619048
                }
                GradientStop {
                    color: "#ff676767"
                    position: 0.634921
                }
                GradientStop {
                    color: "#ff646464"
                    position: 0.650794
                }
                GradientStop {
                    color: "#ff606060"
                    position: 0.666667
                }
                GradientStop {
                    color: "#ff5d5d5d"
                    position: 0.68254
                }
                GradientStop {
                    color: "#ff595959"
                    position: 0.698413
                }
                GradientStop {
                    color: "#ff565656"
                    position: 0.714286
                }
                GradientStop {
                    color: "#ff535353"
                    position: 0.730159
                }
                GradientStop {
                    color: "#ff4f4f4f"
                    position: 0.746032
                }
                GradientStop {
                    color: "#ff4c4c4c"
                    position: 0.761905
                }
                GradientStop {
                    color: "#ff494949"
                    position: 0.777778
                }
                GradientStop {
                    color: "#ff464646"
                    position: 0.793651
                }
                GradientStop {
                    color: "#ff434343"
                    position: 0.809524
                }
                GradientStop {
                    color: "#ff404040"
                    position: 0.825397
                }
                GradientStop {
                    color: "#ff3d3d3d"
                    position: 0.84127
                }
                GradientStop {
                    color: "#ff3b3b3b"
                    position: 0.857143
                }
                GradientStop {
                    color: "#ff383838"
                    position: 0.873016
                }
                GradientStop {
                    color: "#ff363636"
                    position: 0.888889
                }
                GradientStop {
                    color: "#ff333333"
                    position: 0.904762
                }
                GradientStop {
                    color: "#ff313131"
                    position: 0.920635
                }
                GradientStop {
                    color: "#ff2f2f2f"
                    position: 0.936508
                }
                GradientStop {
                    color: "#ff2d2d2d"
                    position: 0.952381
                }
                GradientStop {
                    color: "#ff2b2b2b"
                    position: 0.968254
                }
                GradientStop {
                    color: "#ff2a2a2a"
                    position: 0.984127
                }
                GradientStop {
                    color: "#ff282828"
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
