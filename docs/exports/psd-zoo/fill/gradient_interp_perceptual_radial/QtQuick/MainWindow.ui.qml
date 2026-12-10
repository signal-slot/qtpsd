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
                    color: "#ffffe600"
                    position: 0
                }
                GradientStop {
                    color: "#ffffe11a"
                    position: 0.015873
                }
                GradientStop {
                    color: "#ffffdc29"
                    position: 0.031746
                }
                GradientStop {
                    color: "#ffffd436"
                    position: 0.047619
                }
                GradientStop {
                    color: "#ffffcc41"
                    position: 0.0634921
                }
                GradientStop {
                    color: "#ffffc44a"
                    position: 0.0793651
                }
                GradientStop {
                    color: "#ffffba52"
                    position: 0.0952381
                }
                GradientStop {
                    color: "#ffffb05a"
                    position: 0.111111
                }
                GradientStop {
                    color: "#ffffa560"
                    position: 0.126984
                }
                GradientStop {
                    color: "#ffff9a66"
                    position: 0.142857
                }
                GradientStop {
                    color: "#ffff9269"
                    position: 0.15873
                }
                GradientStop {
                    color: "#ffff8d6b"
                    position: 0.174603
                }
                GradientStop {
                    color: "#ffff886d"
                    position: 0.190476
                }
                GradientStop {
                    color: "#ffff836f"
                    position: 0.206349
                }
                GradientStop {
                    color: "#ffff7d70"
                    position: 0.222222
                }
                GradientStop {
                    color: "#ffff7872"
                    position: 0.238095
                }
                GradientStop {
                    color: "#ffff7273"
                    position: 0.253968
                }
                GradientStop {
                    color: "#ffff6d75"
                    position: 0.269841
                }
                GradientStop {
                    color: "#ffff6876"
                    position: 0.285714
                }
                GradientStop {
                    color: "#ffff6277"
                    position: 0.301587
                }
                GradientStop {
                    color: "#ffff5c78"
                    position: 0.31746
                }
                GradientStop {
                    color: "#ffff5679"
                    position: 0.333333
                }
                GradientStop {
                    color: "#ffff517a"
                    position: 0.349206
                }
                GradientStop {
                    color: "#ffff4b7b"
                    position: 0.365079
                }
                GradientStop {
                    color: "#ffff447c"
                    position: 0.380952
                }
                GradientStop {
                    color: "#ffff3e7d"
                    position: 0.396825
                }
                GradientStop {
                    color: "#ffff377d"
                    position: 0.412698
                }
                GradientStop {
                    color: "#ffff307e"
                    position: 0.428571
                }
                GradientStop {
                    color: "#ffff287f"
                    position: 0.444444
                }
                GradientStop {
                    color: "#ffff207f"
                    position: 0.460317
                }
                GradientStop {
                    color: "#ffff167f"
                    position: 0.47619
                }
                GradientStop {
                    color: "#ffff0980"
                    position: 0.492063
                }
                GradientStop {
                    color: "#fffd0380"
                    position: 0.507937
                }
                GradientStop {
                    color: "#fff80a80"
                    position: 0.52381
                }
                GradientStop {
                    color: "#fff31081"
                    position: 0.539683
                }
                GradientStop {
                    color: "#ffee1581"
                    position: 0.555556
                }
                GradientStop {
                    color: "#ffe71981"
                    position: 0.571429
                }
                GradientStop {
                    color: "#ffe01d81"
                    position: 0.587302
                }
                GradientStop {
                    color: "#ffd92081"
                    position: 0.603175
                }
                GradientStop {
                    color: "#ffd22282"
                    position: 0.619048
                }
                GradientStop {
                    color: "#ffca2482"
                    position: 0.634921
                }
                GradientStop {
                    color: "#ffc22682"
                    position: 0.650794
                }
                GradientStop {
                    color: "#ffb92782"
                    position: 0.666667
                }
                GradientStop {
                    color: "#ffb12882"
                    position: 0.68254
                }
                GradientStop {
                    color: "#ffa82982"
                    position: 0.698413
                }
                GradientStop {
                    color: "#ff9f2981"
                    position: 0.714286
                }
                GradientStop {
                    color: "#ff972981"
                    position: 0.730159
                }
                GradientStop {
                    color: "#ff8e2981"
                    position: 0.746032
                }
                GradientStop {
                    color: "#ff862880"
                    position: 0.761905
                }
                GradientStop {
                    color: "#ff7d2780"
                    position: 0.777778
                }
                GradientStop {
                    color: "#ff742680"
                    position: 0.793651
                }
                GradientStop {
                    color: "#ff6c247f"
                    position: 0.809524
                }
                GradientStop {
                    color: "#ff65237e"
                    position: 0.825397
                }
                GradientStop {
                    color: "#ff5d217e"
                    position: 0.84127
                }
                GradientStop {
                    color: "#ff561e7d"
                    position: 0.857143
                }
                GradientStop {
                    color: "#ff4f1c7d"
                    position: 0.873016
                }
                GradientStop {
                    color: "#ff48197c"
                    position: 0.888889
                }
                GradientStop {
                    color: "#ff42167b"
                    position: 0.904762
                }
                GradientStop {
                    color: "#ff3c137b"
                    position: 0.920635
                }
                GradientStop {
                    color: "#ff370f7a"
                    position: 0.936508
                }
                GradientStop {
                    color: "#ff330c79"
                    position: 0.952381
                }
                GradientStop {
                    color: "#ff2e0779"
                    position: 0.968254
                }
                GradientStop {
                    color: "#ff2b0378"
                    position: 0.984127
                }
                GradientStop {
                    color: "#ff280078"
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
