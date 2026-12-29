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
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        source: "images/grad_stroke.png"
        width: 200
        x: 0
        y: 0
        Shape {
            height: 200
            width: 200
            x: 0
            y: 0
            ShapePath {
                fillRule: ShapePath.OddEvenFill
                strokeColor: "transparent"
                strokeWidth: 0
                fillGradient: LinearGradient {
                    x1: 100
                    x2: 100
                    y1: 205
                    y2: -5
                    GradientStop {
                        color: "#ffff0000"
                        position: 0
                    }
                    GradientStop {
                        color: "#fffb0004"
                        position: 0.015873
                    }
                    GradientStop {
                        color: "#fff70008"
                        position: 0.031746
                    }
                    GradientStop {
                        color: "#fff3000c"
                        position: 0.047619
                    }
                    GradientStop {
                        color: "#ffef0010"
                        position: 0.0634921
                    }
                    GradientStop {
                        color: "#ffeb0014"
                        position: 0.0793651
                    }
                    GradientStop {
                        color: "#ffe70018"
                        position: 0.0952381
                    }
                    GradientStop {
                        color: "#ffe3001c"
                        position: 0.111111
                    }
                    GradientStop {
                        color: "#ffdf0020"
                        position: 0.126984
                    }
                    GradientStop {
                        color: "#ffdb0024"
                        position: 0.142857
                    }
                    GradientStop {
                        color: "#ffd70028"
                        position: 0.15873
                    }
                    GradientStop {
                        color: "#ffd2002d"
                        position: 0.174603
                    }
                    GradientStop {
                        color: "#ffce0031"
                        position: 0.190476
                    }
                    GradientStop {
                        color: "#ffca0035"
                        position: 0.206349
                    }
                    GradientStop {
                        color: "#ffc60039"
                        position: 0.222222
                    }
                    GradientStop {
                        color: "#ffc2003d"
                        position: 0.238095
                    }
                    GradientStop {
                        color: "#ffbe0041"
                        position: 0.253968
                    }
                    GradientStop {
                        color: "#ffba0045"
                        position: 0.269841
                    }
                    GradientStop {
                        color: "#ffb60049"
                        position: 0.285714
                    }
                    GradientStop {
                        color: "#ffb2004d"
                        position: 0.301587
                    }
                    GradientStop {
                        color: "#ffae0051"
                        position: 0.31746
                    }
                    GradientStop {
                        color: "#ffaa0055"
                        position: 0.333333
                    }
                    GradientStop {
                        color: "#ffa60059"
                        position: 0.349206
                    }
                    GradientStop {
                        color: "#ffa2005d"
                        position: 0.365079
                    }
                    GradientStop {
                        color: "#ff9e0061"
                        position: 0.380952
                    }
                    GradientStop {
                        color: "#ff9a0065"
                        position: 0.396825
                    }
                    GradientStop {
                        color: "#ff960069"
                        position: 0.412698
                    }
                    GradientStop {
                        color: "#ff92006d"
                        position: 0.428571
                    }
                    GradientStop {
                        color: "#ff8e0071"
                        position: 0.444444
                    }
                    GradientStop {
                        color: "#ff8a0075"
                        position: 0.460317
                    }
                    GradientStop {
                        color: "#ff860079"
                        position: 0.47619
                    }
                    GradientStop {
                        color: "#ff82007d"
                        position: 0.492063
                    }
                    GradientStop {
                        color: "#ff7d0082"
                        position: 0.507937
                    }
                    GradientStop {
                        color: "#ff790086"
                        position: 0.52381
                    }
                    GradientStop {
                        color: "#ff75008a"
                        position: 0.539683
                    }
                    GradientStop {
                        color: "#ff71008e"
                        position: 0.555556
                    }
                    GradientStop {
                        color: "#ff6d0092"
                        position: 0.571429
                    }
                    GradientStop {
                        color: "#ff690096"
                        position: 0.587302
                    }
                    GradientStop {
                        color: "#ff65009a"
                        position: 0.603175
                    }
                    GradientStop {
                        color: "#ff61009e"
                        position: 0.619048
                    }
                    GradientStop {
                        color: "#ff5d00a2"
                        position: 0.634921
                    }
                    GradientStop {
                        color: "#ff5900a6"
                        position: 0.650794
                    }
                    GradientStop {
                        color: "#ff5500aa"
                        position: 0.666667
                    }
                    GradientStop {
                        color: "#ff5100ae"
                        position: 0.68254
                    }
                    GradientStop {
                        color: "#ff4d00b2"
                        position: 0.698413
                    }
                    GradientStop {
                        color: "#ff4900b6"
                        position: 0.714286
                    }
                    GradientStop {
                        color: "#ff4500ba"
                        position: 0.730159
                    }
                    GradientStop {
                        color: "#ff4100be"
                        position: 0.746032
                    }
                    GradientStop {
                        color: "#ff3d00c2"
                        position: 0.761905
                    }
                    GradientStop {
                        color: "#ff3900c6"
                        position: 0.777778
                    }
                    GradientStop {
                        color: "#ff3500ca"
                        position: 0.793651
                    }
                    GradientStop {
                        color: "#ff3100ce"
                        position: 0.809524
                    }
                    GradientStop {
                        color: "#ff2d00d2"
                        position: 0.825397
                    }
                    GradientStop {
                        color: "#ff2800d7"
                        position: 0.84127
                    }
                    GradientStop {
                        color: "#ff2400db"
                        position: 0.857143
                    }
                    GradientStop {
                        color: "#ff2000df"
                        position: 0.873016
                    }
                    GradientStop {
                        color: "#ff1c00e3"
                        position: 0.888889
                    }
                    GradientStop {
                        color: "#ff1800e7"
                        position: 0.904762
                    }
                    GradientStop {
                        color: "#ff1400eb"
                        position: 0.920635
                    }
                    GradientStop {
                        color: "#ff1000ef"
                        position: 0.936508
                    }
                    GradientStop {
                        color: "#ff0c00f3"
                        position: 0.952381
                    }
                    GradientStop {
                        color: "#ff0800f7"
                        position: 0.968254
                    }
                    GradientStop {
                        color: "#ff0400fb"
                        position: 0.984127
                    }
                    GradientStop {
                        color: "#ff0000ff"
                        position: 1
                    }
                }
                PathMove {
                    x: 0
                    y: -5
                }
                PathLine {
                    x: 205
                    y: -5
                }
                PathLine {
                    x: 205
                    y: 0
                }
                PathLine {
                    x: 205
                    y: 205
                }
                PathLine {
                    x: 200
                    y: 205
                }
                PathLine {
                    x: -5
                    y: 205
                }
                PathLine {
                    x: -5
                    y: 200
                }
                PathLine {
                    x: -5
                    y: -5
                }
                PathLine {
                    x: 0
                    y: -5
                }
                PathMove {
                    x: 5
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
                PathLine {
                    x: 200
                    y: 0
                }
                PathLine {
                    x: 200
                    y: 200
                }
                PathLine {
                    x: 5
                    y: 200
                }
            }
        }
    }
}
