import QtQuick
import QtQuick.Effects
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
        source: "images/gradient_overlay_target.png"
        width: 200
        x: 0
        y: 0
        Item {
            anchors.fill: parent
            layer.enabled: true
            Image {
                id: _gomask_0
                anchors.fill: parent
                source: "images/gradient_overlay_target.png"
                visible: false
            }
            Shape {
                anchors.fill: parent
                ShapePath {
                    fillRule: ShapePath.OddEvenFill
                    strokeColor: "transparent"
                    strokeWidth: 0
                    fillGradient: LinearGradient {
                        x1: 100
                        x2: 100
                        y1: 200
                        y2: 0
                        GradientStop {
                            color: "#ffff0000"
                            position: 0
                        }
                        GradientStop {
                            color: "#ff0000ff"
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
            layer.effect: MultiEffect {
                maskEnabled: true
                maskSource: _gomask_0
                maskSpreadAtMin: 1
                maskThresholdMin: 0.5
            }
        }
    }
}
