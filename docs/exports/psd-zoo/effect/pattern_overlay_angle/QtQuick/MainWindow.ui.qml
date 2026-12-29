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
        height: 142
        width: 142
        x: 29
        y: 29
        Rectangle {
            color: "#ff808080"
            height: 140
            width: 140
            x: 0.999995
            y: 0.999995
        }
        Shape {
            height: 142
            width: 142
            x: 0
            y: 0
            Image {
                id: _pattern_overlay_2_tile
                source: "images/pattern_34503e35_e962_764c_9030_58be03b4b278.png"
                visible: false
            }
            ShaderEffectSource {
                id: _pattern_overlay_2
                height: 16
                sourceItem: _pattern_overlay_2_tile
                visible: false
                width: 16
                wrapMode: ShaderEffectSource.Repeat
            }
            ShapePath {
                fillColor: _pattern_overlay_2.GraphicsInfo.api === GraphicsInfo.Software ? "transparent" : "#c194c1"
                fillItem: _pattern_overlay_2
                fillRule: ShapePath.OddEvenFill
                fillTransform: PlanarTransform.fromTranslate(-29, -29).times(PlanarTransform.fromRotate(-30))
                strokeColor: "transparent"
                strokeWidth: 0
                PathMove {
                    x: 0.999995
                    y: 0.999995
                }
                PathLine {
                    x: 141
                    y: 0.999995
                }
                PathLine {
                    x: 141
                    y: 141
                }
                PathLine {
                    x: 0.999995
                    y: 141
                }
                PathLine {
                    x: 0.999995
                    y: 0.999995
                }
            }
        }
    }
}
