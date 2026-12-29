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
        height: 163
        width: 162
        x: 19
        y: 18
        Rectangle {
            color: "#ffffffff"
            height: 140
            radius: 70
            width: 140
            x: 11
            y: 12
        }
        Shape {
            height: 163
            width: 162
            x: 0
            y: 0
            Image {
                id: _pattern_stroke_2_tile
                source: "images/pattern_34503e35_e962_764c_9030_58be03b4b278.png"
                visible: false
            }
            ShaderEffectSource {
                id: _pattern_stroke_2
                height: 16
                sourceItem: _pattern_stroke_2_tile
                visible: false
                width: 16
                wrapMode: ShaderEffectSource.Repeat
            }
            ShapePath {
                fillColor: _pattern_stroke_2.GraphicsInfo.api === GraphicsInfo.Software ? "transparent" : "#c194c1"
                fillItem: _pattern_stroke_2
                fillRule: ShapePath.WindingFill
                fillTransform: PlanarTransform.fromTranslate(-19, -18).times(PlanarTransform.fromRotate(-45)).times(PlanarTransform.fromScale(0.5, 0.5))
                strokeColor: "transparent"
                strokeWidth: 0
                PathMove {
                    x: 0.999995
                    y: 82
                }
                PathCubic {
                    control1X: 0.999995
                    control1Y: 60.5336
                    control2X: 10.461
                    control2Y: 39.4019
                    x: 24.4315
                    y: 25.4315
                }
                PathCubic {
                    control1X: 38.4019
                    control1Y: 11.461
                    control2X: 59.5336
                    control2Y: 2
                    x: 81
                    y: 2
                }
                PathCubic {
                    control1X: 102.466
                    control1Y: 2
                    control2X: 123.598
                    control2Y: 11.461
                    x: 137.569
                    y: 25.4315
                }
                PathCubic {
                    control1X: 151.539
                    control1Y: 39.4019
                    control2X: 161
                    control2Y: 60.5336
                    x: 161
                    y: 82
                }
                PathCubic {
                    control1X: 161
                    control1Y: 103.466
                    control2X: 151.539
                    control2Y: 124.598
                    x: 137.569
                    y: 138.569
                }
                PathCubic {
                    control1X: 123.598
                    control1Y: 152.539
                    control2X: 102.466
                    control2Y: 162
                    x: 81
                    y: 162
                }
                PathCubic {
                    control1X: 59.5336
                    control1Y: 162
                    control2X: 38.4019
                    control2Y: 152.539
                    x: 24.4315
                    y: 138.569
                }
                PathCubic {
                    control1X: 10.461
                    control1Y: 124.598
                    control2X: 0.999995
                    control2Y: 103.466
                    x: 0.999995
                    y: 82
                }
                PathMove {
                    x: 21
                    y: 82
                }
                PathCubic {
                    control1X: 21
                    control1Y: 99.1936
                    control2X: 27.209
                    control2Y: 113.062
                    x: 38.5736
                    y: 124.426
                }
                PathCubic {
                    control1X: 49.9381
                    control1Y: 135.791
                    control2X: 63.8064
                    control2Y: 142
                    x: 81
                    y: 142
                }
                PathCubic {
                    control1X: 98.1936
                    control1Y: 142
                    control2X: 112.062
                    control2Y: 135.791
                    x: 123.426
                    y: 124.426
                }
                PathCubic {
                    control1X: 134.791
                    control1Y: 113.062
                    control2X: 141
                    control2Y: 99.1936
                    x: 141
                    y: 82
                }
                PathCubic {
                    control1X: 141
                    control1Y: 64.8064
                    control2X: 134.791
                    control2Y: 50.9381
                    x: 123.426
                    y: 39.5736
                }
                PathCubic {
                    control1X: 112.062
                    control1Y: 28.209
                    control2X: 98.1936
                    control2Y: 22
                    x: 81
                    y: 22
                }
                PathCubic {
                    control1X: 63.8064
                    control1Y: 22
                    control2X: 49.9381
                    control2Y: 28.209
                    x: 38.5736
                    y: 39.5736
                }
                PathCubic {
                    control1X: 27.209
                    control1Y: 50.9381
                    control2X: 21
                    control2Y: 64.8064
                    x: 21
                    y: 82
                }
            }
        }
    }
}
