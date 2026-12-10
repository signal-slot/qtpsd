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
        height: 156
        width: 156
        x: 22
        y: 22
        Rectangle {
            color: "#fff5f5f5"
            height: 140
            width: 140
            x: 8
            y: 8
        }
        Shape {
            height: 156
            width: 156
            x: 0
            y: 0
            ShapePath {
                fillRule: ShapePath.WindingFill
                strokeColor: "transparent"
                strokeWidth: 0
                fillGradient: LinearGradient {
                    x1: 0
                    x2: 156
                    y1: 78
                    y2: 78
                    GradientStop {
                        color: "#ffff0000"
                        position: 0
                    }
                    GradientStop {
                        color: "#fffd0a0e"
                        position: 0.015873
                    }
                    GradientStop {
                        color: "#fffb1218"
                        position: 0.031746
                    }
                    GradientStop {
                        color: "#fff91920"
                        position: 0.047619
                    }
                    GradientStop {
                        color: "#fff61e26"
                        position: 0.0634921
                    }
                    GradientStop {
                        color: "#fff4232d"
                        position: 0.0793651
                    }
                    GradientStop {
                        color: "#fff12732"
                        position: 0.0952381
                    }
                    GradientStop {
                        color: "#ffee2b38"
                        position: 0.111111
                    }
                    GradientStop {
                        color: "#ffeb2f3d"
                        position: 0.126984
                    }
                    GradientStop {
                        color: "#ffe83242"
                        position: 0.142857
                    }
                    GradientStop {
                        color: "#ffe53547"
                        position: 0.15873
                    }
                    GradientStop {
                        color: "#ffe2384c"
                        position: 0.174603
                    }
                    GradientStop {
                        color: "#ffde3b50"
                        position: 0.190476
                    }
                    GradientStop {
                        color: "#ffdb3e55"
                        position: 0.206349
                    }
                    GradientStop {
                        color: "#ffd74059"
                        position: 0.222222
                    }
                    GradientStop {
                        color: "#ffd3425e"
                        position: 0.238095
                    }
                    GradientStop {
                        color: "#ffd04562"
                        position: 0.253968
                    }
                    GradientStop {
                        color: "#ffcc4667"
                        position: 0.269841
                    }
                    GradientStop {
                        color: "#ffc8486b"
                        position: 0.285714
                    }
                    GradientStop {
                        color: "#ffc44a6f"
                        position: 0.301587
                    }
                    GradientStop {
                        color: "#ffbf4b74"
                        position: 0.31746
                    }
                    GradientStop {
                        color: "#ffbb4d78"
                        position: 0.333333
                    }
                    GradientStop {
                        color: "#ffb74e7c"
                        position: 0.349206
                    }
                    GradientStop {
                        color: "#ffb34f80"
                        position: 0.365079
                    }
                    GradientStop {
                        color: "#ffae5084"
                        position: 0.380952
                    }
                    GradientStop {
                        color: "#ffaa5188"
                        position: 0.396825
                    }
                    GradientStop {
                        color: "#ffa5528c"
                        position: 0.412698
                    }
                    GradientStop {
                        color: "#ffa15290"
                        position: 0.428571
                    }
                    GradientStop {
                        color: "#ff9c5395"
                        position: 0.444444
                    }
                    GradientStop {
                        color: "#ff985398"
                        position: 0.460317
                    }
                    GradientStop {
                        color: "#ff93539c"
                        position: 0.47619
                    }
                    GradientStop {
                        color: "#ff8f53a0"
                        position: 0.492063
                    }
                    GradientStop {
                        color: "#ff8a53a4"
                        position: 0.507937
                    }
                    GradientStop {
                        color: "#ff8553a8"
                        position: 0.52381
                    }
                    GradientStop {
                        color: "#ff8152ac"
                        position: 0.539683
                    }
                    GradientStop {
                        color: "#ff7c52b0"
                        position: 0.555556
                    }
                    GradientStop {
                        color: "#ff7751b4"
                        position: 0.571429
                    }
                    GradientStop {
                        color: "#ff7351b7"
                        position: 0.587302
                    }
                    GradientStop {
                        color: "#ff6e50bb"
                        position: 0.603175
                    }
                    GradientStop {
                        color: "#ff6a4fbe"
                        position: 0.619048
                    }
                    GradientStop {
                        color: "#ff654ec2"
                        position: 0.634921
                    }
                    GradientStop {
                        color: "#ff614cc6"
                        position: 0.650794
                    }
                    GradientStop {
                        color: "#ff5c4bc9"
                        position: 0.666667
                    }
                    GradientStop {
                        color: "#ff584acc"
                        position: 0.68254
                    }
                    GradientStop {
                        color: "#ff5348d0"
                        position: 0.698413
                    }
                    GradientStop {
                        color: "#ff4f46d3"
                        position: 0.714286
                    }
                    GradientStop {
                        color: "#ff4a44d6"
                        position: 0.730159
                    }
                    GradientStop {
                        color: "#ff4642d9"
                        position: 0.746032
                    }
                    GradientStop {
                        color: "#ff4240dc"
                        position: 0.761905
                    }
                    GradientStop {
                        color: "#ff3d3ee0"
                        position: 0.777778
                    }
                    GradientStop {
                        color: "#ff393be2"
                        position: 0.793651
                    }
                    GradientStop {
                        color: "#ff3539e5"
                        position: 0.809524
                    }
                    GradientStop {
                        color: "#ff3136e8"
                        position: 0.825397
                    }
                    GradientStop {
                        color: "#ff2c33eb"
                        position: 0.84127
                    }
                    GradientStop {
                        color: "#ff2830ed"
                        position: 0.857143
                    }
                    GradientStop {
                        color: "#ff242df0"
                        position: 0.873016
                    }
                    GradientStop {
                        color: "#ff2029f2"
                        position: 0.888889
                    }
                    GradientStop {
                        color: "#ff1b25f4"
                        position: 0.904762
                    }
                    GradientStop {
                        color: "#ff1721f6"
                        position: 0.920635
                    }
                    GradientStop {
                        color: "#ff131cf8"
                        position: 0.936508
                    }
                    GradientStop {
                        color: "#ff0e17fa"
                        position: 0.952381
                    }
                    GradientStop {
                        color: "#ff0911fc"
                        position: 0.968254
                    }
                    GradientStop {
                        color: "#ff0409fe"
                        position: 0.984127
                    }
                    GradientStop {
                        color: "#ff0000ff"
                        position: 1
                    }
                }
                PathMove {
                    x: 8
                    y: 0.999995
                }
                PathLine {
                    x: 148
                    y: 0.999995
                }
                PathLine {
                    x: 155
                    y: 0.999995
                }
                PathLine {
                    x: 155
                    y: 8
                }
                PathLine {
                    x: 155
                    y: 148
                }
                PathLine {
                    x: 155
                    y: 155
                }
                PathLine {
                    x: 148
                    y: 155
                }
                PathLine {
                    x: 8
                    y: 155
                }
                PathLine {
                    x: 0.999995
                    y: 155
                }
                PathLine {
                    x: 0.999995
                    y: 148
                }
                PathLine {
                    x: 0.999995
                    y: 8
                }
                PathLine {
                    x: 0.999995
                    y: 0.999995
                }
                PathLine {
                    x: 8
                    y: 0.999995
                }
                PathMove {
                    x: 15
                    y: 8
                }
                PathLine {
                    x: 15
                    y: 148
                }
                PathLine {
                    x: 8
                    y: 148
                }
                PathLine {
                    x: 8
                    y: 141
                }
                PathLine {
                    x: 148
                    y: 141
                }
                PathLine {
                    x: 148
                    y: 148
                }
                PathLine {
                    x: 141
                    y: 148
                }
                PathLine {
                    x: 141
                    y: 8
                }
                PathLine {
                    x: 148
                    y: 8
                }
                PathLine {
                    x: 148
                    y: 15
                }
                PathLine {
                    x: 8
                    y: 15
                }
                PathLine {
                    x: 8
                    y: 8
                }
                PathLine {
                    x: 15
                    y: 8
                }
            }
        }
    }
}
