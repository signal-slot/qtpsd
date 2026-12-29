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
        height: 162
        width: 162
        x: 19
        y: 19
        Rectangle {
            color: "transparent"
            height: 160
            radius: 80
            width: 160
            x: 1
            y: 1
        }
        Shape {
            height: 162
            width: 162
            x: 0
            y: 0
            z: -1
            Image {
                id: _pattern_fill_2_tile
                source: "images/pattern_34503e35_e962_764c_9030_58be03b4b278.png"
                visible: false
            }
            ShaderEffectSource {
                id: _pattern_fill_2
                height: 16
                sourceItem: _pattern_fill_2_tile
                visible: false
                width: 16
                wrapMode: ShaderEffectSource.Repeat
            }
            ShapePath {
                fillColor: _pattern_fill_2.GraphicsInfo.api === GraphicsInfo.Software ? "transparent" : "#c194c1"
                fillItem: _pattern_fill_2
                fillRule: ShapePath.OddEvenFill
                fillTransform: PlanarTransform.fromTranslate(-19, -19).times(PlanarTransform.fromRotate(-30))
                strokeColor: "transparent"
                strokeWidth: 0
                PathMove {
                    x: 1
                    y: 81
                }
                PathCubic {
                    control1X: 1
                    control1Y: 36.8172
                    control2X: 36.8172
                    control2Y: 1
                    x: 81
                    y: 1
                }
                PathCubic {
                    control1X: 125.183
                    control1Y: 1
                    control2X: 161
                    control2Y: 36.8172
                    x: 161
                    y: 81
                }
                PathCubic {
                    control1X: 161
                    control1Y: 125.183
                    control2X: 125.183
                    control2Y: 161
                    x: 81
                    y: 161
                }
                PathCubic {
                    control1X: 36.8172
                    control1Y: 161
                    control2X: 1
                    control2Y: 125.183
                    x: 1
                    y: 81
                }
            }
        }
    }
}
