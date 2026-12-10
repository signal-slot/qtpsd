import QtQuick

Item {
    height: 200
    width: 200
    Image {
        id: _adj_lut_0
        source: "images/gradient_map_1_lut.png"
        visible: false
    }
    Item {
        id: _adj_src_0
        anchors.fill: parent
        layer.enabled: true
        Image {
            fillMode: Image.PreserveAspectFit
            height: 200
            source: "images/background.png"
            width: 200
            x: 0
            y: 0
        }
        Rectangle {
            height: 200
            width: 200
            x: 0
            y: 0
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop {
                    color: "#ff000000"
                    position: 0
                }
                GradientStop {
                    color: "#ff020202"
                    position: 0.015873
                }
                GradientStop {
                    color: "#ff040404"
                    position: 0.031746
                }
                GradientStop {
                    color: "#ff070707"
                    position: 0.047619
                }
                GradientStop {
                    color: "#ff0a0a0a"
                    position: 0.0634921
                }
                GradientStop {
                    color: "#ff0c0c0c"
                    position: 0.0793651
                }
                GradientStop {
                    color: "#ff0f0f0f"
                    position: 0.0952381
                }
                GradientStop {
                    color: "#ff131313"
                    position: 0.111111
                }
                GradientStop {
                    color: "#ff161616"
                    position: 0.126984
                }
                GradientStop {
                    color: "#ff191919"
                    position: 0.142857
                }
                GradientStop {
                    color: "#ff1d1d1d"
                    position: 0.15873
                }
                GradientStop {
                    color: "#ff212121"
                    position: 0.174603
                }
                GradientStop {
                    color: "#ff242424"
                    position: 0.190476
                }
                GradientStop {
                    color: "#ff282828"
                    position: 0.206349
                }
                GradientStop {
                    color: "#ff2c2c2c"
                    position: 0.222222
                }
                GradientStop {
                    color: "#ff313131"
                    position: 0.238095
                }
                GradientStop {
                    color: "#ff353535"
                    position: 0.253968
                }
                GradientStop {
                    color: "#ff393939"
                    position: 0.269841
                }
                GradientStop {
                    color: "#ff3e3e3e"
                    position: 0.285714
                }
                GradientStop {
                    color: "#ff424242"
                    position: 0.301587
                }
                GradientStop {
                    color: "#ff474747"
                    position: 0.31746
                }
                GradientStop {
                    color: "#ff4c4c4c"
                    position: 0.333333
                }
                GradientStop {
                    color: "#ff505050"
                    position: 0.349206
                }
                GradientStop {
                    color: "#ff555555"
                    position: 0.365079
                }
                GradientStop {
                    color: "#ff5a5a5a"
                    position: 0.380952
                }
                GradientStop {
                    color: "#ff5f5f5f"
                    position: 0.396825
                }
                GradientStop {
                    color: "#ff646464"
                    position: 0.412698
                }
                GradientStop {
                    color: "#ff696969"
                    position: 0.428571
                }
                GradientStop {
                    color: "#ff6e6e6e"
                    position: 0.444444
                }
                GradientStop {
                    color: "#ff737373"
                    position: 0.460317
                }
                GradientStop {
                    color: "#ff787878"
                    position: 0.47619
                }
                GradientStop {
                    color: "#ff7d7d7d"
                    position: 0.492063
                }
                GradientStop {
                    color: "#ff828282"
                    position: 0.507937
                }
                GradientStop {
                    color: "#ff878787"
                    position: 0.52381
                }
                GradientStop {
                    color: "#ff8c8c8c"
                    position: 0.539683
                }
                GradientStop {
                    color: "#ff919191"
                    position: 0.555556
                }
                GradientStop {
                    color: "#ff969696"
                    position: 0.571429
                }
                GradientStop {
                    color: "#ff9b9b9b"
                    position: 0.587302
                }
                GradientStop {
                    color: "#ffa0a0a0"
                    position: 0.603175
                }
                GradientStop {
                    color: "#ffa5a5a5"
                    position: 0.619048
                }
                GradientStop {
                    color: "#ffaaaaaa"
                    position: 0.634921
                }
                GradientStop {
                    color: "#ffafafaf"
                    position: 0.650794
                }
                GradientStop {
                    color: "#ffb3b3b3"
                    position: 0.666667
                }
                GradientStop {
                    color: "#ffb8b8b8"
                    position: 0.68254
                }
                GradientStop {
                    color: "#ffbdbdbd"
                    position: 0.698413
                }
                GradientStop {
                    color: "#ffc1c1c1"
                    position: 0.714286
                }
                GradientStop {
                    color: "#ffc6c6c6"
                    position: 0.730159
                }
                GradientStop {
                    color: "#ffcacaca"
                    position: 0.746032
                }
                GradientStop {
                    color: "#ffcecece"
                    position: 0.761905
                }
                GradientStop {
                    color: "#ffd3d3d3"
                    position: 0.777778
                }
                GradientStop {
                    color: "#ffd7d7d7"
                    position: 0.793651
                }
                GradientStop {
                    color: "#ffdbdbdb"
                    position: 0.809524
                }
                GradientStop {
                    color: "#ffdedede"
                    position: 0.825397
                }
                GradientStop {
                    color: "#ffe2e2e2"
                    position: 0.84127
                }
                GradientStop {
                    color: "#ffe6e6e6"
                    position: 0.857143
                }
                GradientStop {
                    color: "#ffe9e9e9"
                    position: 0.873016
                }
                GradientStop {
                    color: "#ffececec"
                    position: 0.888889
                }
                GradientStop {
                    color: "#fff0f0f0"
                    position: 0.904762
                }
                GradientStop {
                    color: "#fff3f3f3"
                    position: 0.920635
                }
                GradientStop {
                    color: "#fff5f5f5"
                    position: 0.936508
                }
                GradientStop {
                    color: "#fff8f8f8"
                    position: 0.952381
                }
                GradientStop {
                    color: "#fffbfbfb"
                    position: 0.968254
                }
                GradientStop {
                    color: "#fffdfdfd"
                    position: 0.984127
                }
                GradientStop {
                    color: "#ffffffff"
                    position: 1
                }
            }
        }
        layer.effect: ShaderEffect {
            fragmentShader: "adjustment.frag.qsb"
            property int adjustmentType: 13
            property real adjWeight: 1
            property real bal_hi_cr: 0
            property real bal_hi_mg: 0
            property real bal_hi_yb: 0
            property real bal_mid_cr: 0
            property real bal_mid_mg: 0
            property real bal_mid_yb: 0
            property real bal_preserveLum: 0
            property real bal_shadow_cr: 0
            property real bal_shadow_mg: 0
            property real bal_shadow_yb: 0
            property real brightness: 0
            property real brit_modern: 0
            property real brit_pivot: 0.5
            property real bw_blue: 20
            property real bw_cyan: 60
            property real bw_green: 40
            property real bw_magenta: 80
            property real bw_red: 40
            property real bw_yellow: 60
            property real contrast: 0
            property real exposure: 0
            property real gamma: 1
            property real hueShift: 0
            property real lightnessShift: 0
            property real lvlB_highlightIn: 1
            property real lvlB_highlightOut: 1
            property real lvlB_midtone: 1
            property real lvlB_shadowIn: 0
            property real lvlB_shadowOut: 0
            property real lvlG_highlightIn: 1
            property real lvlG_highlightOut: 1
            property real lvlG_midtone: 1
            property real lvlG_shadowIn: 0
            property real lvlG_shadowOut: 0
            property real lvlR_highlightIn: 1
            property real lvlR_highlightOut: 1
            property real lvlR_midtone: 1
            property real lvlR_shadowIn: 0
            property real lvlR_shadowOut: 0
            property real lvl_highlightIn: 1
            property real lvl_highlightOut: 1
            property real lvl_midtone: 1
            property real lvl_shadowIn: 0
            property real lvl_shadowOut: 0
            property real mixr_mono: 0
            property real mixr_outB_b: 100
            property real mixr_outB_c: 0
            property real mixr_outB_g: 0
            property real mixr_outB_r: 0
            property real mixr_outG_b: 0
            property real mixr_outG_c: 0
            property real mixr_outG_g: 100
            property real mixr_outG_r: 0
            property real mixr_outR_b: 0
            property real mixr_outR_c: 0
            property real mixr_outR_g: 0
            property real mixr_outR_r: 100
            property real offset: 0
            property real phfl_b: 1
            property real phfl_density: 0
            property real phfl_g: 1
            property real phfl_preserveLum: 0
            property real phfl_r: 1
            property real posterizeLevels: 4
            property real saturationShift: 0
            property real thresholdLevel: 0.5
            property real useWeightMask: 0
            property real vibrance: 0
            property real vibranceSat: 0
            property var curvesLUT: _adj_lut_0
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
    }
}
