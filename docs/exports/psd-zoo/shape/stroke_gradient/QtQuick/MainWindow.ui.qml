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
        height: 148
        width: 148
        x: 26
        y: 26
        Rectangle {
            color: "#ffe6e6e6"
            height: 140
            width: 140
            x: 4
            y: 4
        }
        Shape {
            height: 148
            width: 148
            x: 0
            y: 0
            ShapePath {
                fillRule: ShapePath.WindingFill
                strokeColor: "transparent"
                strokeWidth: 0
                fillGradient: LinearGradient {
                    x1: 0
                    x2: 148
                    y1: 74
                    y2: 74
                    GradientStop {
                        color: "#ffff0000"
                        position: 0
                    }
                    GradientStop {
                        color: "#fffd0200"
                        position: 0.015873
                    }
                    GradientStop {
                        color: "#fffb0400"
                        position: 0.031746
                    }
                    GradientStop {
                        color: "#fff80700"
                        position: 0.047619
                    }
                    GradientStop {
                        color: "#fff50a00"
                        position: 0.0634921
                    }
                    GradientStop {
                        color: "#fff30c00"
                        position: 0.0793651
                    }
                    GradientStop {
                        color: "#fff00f00"
                        position: 0.0952381
                    }
                    GradientStop {
                        color: "#ffec1300"
                        position: 0.111111
                    }
                    GradientStop {
                        color: "#ffe91600"
                        position: 0.126984
                    }
                    GradientStop {
                        color: "#ffe61900"
                        position: 0.142857
                    }
                    GradientStop {
                        color: "#ffe21d00"
                        position: 0.15873
                    }
                    GradientStop {
                        color: "#ffde2100"
                        position: 0.174603
                    }
                    GradientStop {
                        color: "#ffdb2400"
                        position: 0.190476
                    }
                    GradientStop {
                        color: "#ffd72800"
                        position: 0.206349
                    }
                    GradientStop {
                        color: "#ffd32c00"
                        position: 0.222222
                    }
                    GradientStop {
                        color: "#ffce3100"
                        position: 0.238095
                    }
                    GradientStop {
                        color: "#ffca3500"
                        position: 0.253968
                    }
                    GradientStop {
                        color: "#ffc63900"
                        position: 0.269841
                    }
                    GradientStop {
                        color: "#ffc13e00"
                        position: 0.285714
                    }
                    GradientStop {
                        color: "#ffbd4200"
                        position: 0.301587
                    }
                    GradientStop {
                        color: "#ffb84700"
                        position: 0.31746
                    }
                    GradientStop {
                        color: "#ffb34c00"
                        position: 0.333333
                    }
                    GradientStop {
                        color: "#ffaf5000"
                        position: 0.349206
                    }
                    GradientStop {
                        color: "#ffaa5500"
                        position: 0.365079
                    }
                    GradientStop {
                        color: "#ffa55a00"
                        position: 0.380952
                    }
                    GradientStop {
                        color: "#ffa05f00"
                        position: 0.396825
                    }
                    GradientStop {
                        color: "#ff9b6400"
                        position: 0.412698
                    }
                    GradientStop {
                        color: "#ff966900"
                        position: 0.428571
                    }
                    GradientStop {
                        color: "#ff916e00"
                        position: 0.444444
                    }
                    GradientStop {
                        color: "#ff8c7300"
                        position: 0.460317
                    }
                    GradientStop {
                        color: "#ff877800"
                        position: 0.47619
                    }
                    GradientStop {
                        color: "#ff827d00"
                        position: 0.492063
                    }
                    GradientStop {
                        color: "#ff7d8200"
                        position: 0.507937
                    }
                    GradientStop {
                        color: "#ff788700"
                        position: 0.52381
                    }
                    GradientStop {
                        color: "#ff738c00"
                        position: 0.539683
                    }
                    GradientStop {
                        color: "#ff6e9100"
                        position: 0.555556
                    }
                    GradientStop {
                        color: "#ff699600"
                        position: 0.571429
                    }
                    GradientStop {
                        color: "#ff649b00"
                        position: 0.587302
                    }
                    GradientStop {
                        color: "#ff5fa000"
                        position: 0.603175
                    }
                    GradientStop {
                        color: "#ff5aa500"
                        position: 0.619048
                    }
                    GradientStop {
                        color: "#ff55aa00"
                        position: 0.634921
                    }
                    GradientStop {
                        color: "#ff50af00"
                        position: 0.650794
                    }
                    GradientStop {
                        color: "#ff4cb300"
                        position: 0.666667
                    }
                    GradientStop {
                        color: "#ff47b800"
                        position: 0.68254
                    }
                    GradientStop {
                        color: "#ff42bd00"
                        position: 0.698413
                    }
                    GradientStop {
                        color: "#ff3ec100"
                        position: 0.714286
                    }
                    GradientStop {
                        color: "#ff39c600"
                        position: 0.730159
                    }
                    GradientStop {
                        color: "#ff35ca00"
                        position: 0.746032
                    }
                    GradientStop {
                        color: "#ff31ce00"
                        position: 0.761905
                    }
                    GradientStop {
                        color: "#ff2cd300"
                        position: 0.777778
                    }
                    GradientStop {
                        color: "#ff28d700"
                        position: 0.793651
                    }
                    GradientStop {
                        color: "#ff24db00"
                        position: 0.809524
                    }
                    GradientStop {
                        color: "#ff21de00"
                        position: 0.825397
                    }
                    GradientStop {
                        color: "#ff1de200"
                        position: 0.84127
                    }
                    GradientStop {
                        color: "#ff19e600"
                        position: 0.857143
                    }
                    GradientStop {
                        color: "#ff16e900"
                        position: 0.873016
                    }
                    GradientStop {
                        color: "#ff13ec00"
                        position: 0.888889
                    }
                    GradientStop {
                        color: "#ff0ff000"
                        position: 0.904762
                    }
                    GradientStop {
                        color: "#ff0cf300"
                        position: 0.920635
                    }
                    GradientStop {
                        color: "#ff0af500"
                        position: 0.936508
                    }
                    GradientStop {
                        color: "#ff07f800"
                        position: 0.952381
                    }
                    GradientStop {
                        color: "#ff04fb00"
                        position: 0.968254
                    }
                    GradientStop {
                        color: "#ff02fd00"
                        position: 0.984127
                    }
                    GradientStop {
                        color: "#ff00ff00"
                        position: 1
                    }
                }
                PathMove {
                    x: 4
                    y: 1.5
                }
                PathLine {
                    x: 144
                    y: 1.5
                }
                PathLine {
                    x: 146.5
                    y: 1.5
                }
                PathLine {
                    x: 146.5
                    y: 4
                }
                PathLine {
                    x: 146.5
                    y: 144
                }
                PathLine {
                    x: 146.5
                    y: 146.5
                }
                PathLine {
                    x: 144
                    y: 146.5
                }
                PathLine {
                    x: 4
                    y: 146.5
                }
                PathLine {
                    x: 1.5
                    y: 146.5
                }
                PathLine {
                    x: 1.5
                    y: 144
                }
                PathLine {
                    x: 1.5
                    y: 4
                }
                PathLine {
                    x: 1.5
                    y: 1.5
                }
                PathLine {
                    x: 4
                    y: 1.5
                }
                PathMove {
                    x: 6.5
                    y: 4
                }
                PathLine {
                    x: 6.5
                    y: 144
                }
                PathLine {
                    x: 4
                    y: 144
                }
                PathLine {
                    x: 4
                    y: 141.5
                }
                PathLine {
                    x: 144
                    y: 141.5
                }
                PathLine {
                    x: 144
                    y: 144
                }
                PathLine {
                    x: 141.5
                    y: 144
                }
                PathLine {
                    x: 141.5
                    y: 4
                }
                PathLine {
                    x: 144
                    y: 4
                }
                PathLine {
                    x: 144
                    y: 6.5
                }
                PathLine {
                    x: 4
                    y: 6.5
                }
                PathLine {
                    x: 4
                    y: 4
                }
                PathLine {
                    x: 6.5
                    y: 4
                }
            }
        }
    }
}
