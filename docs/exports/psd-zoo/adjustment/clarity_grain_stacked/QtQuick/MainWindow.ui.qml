import QtQuick
import QtQuick.Shapes

Item {
    height: 200
    width: 200
    Item {
        id: _adj_src_2
        anchors.fill: parent
        layer.enabled: true
        Item {
            id: _adj_src_0
            anchors.fill: parent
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
                            color: "#ff282828"
                            position: 0
                        }
                        GradientStop {
                            color: "#ff292929"
                            position: 0.015873
                        }
                        GradientStop {
                            color: "#ff2b2b2b"
                            position: 0.031746
                        }
                        GradientStop {
                            color: "#ff2d2d2d"
                            position: 0.047619
                        }
                        GradientStop {
                            color: "#ff2f2f2f"
                            position: 0.0634921
                        }
                        GradientStop {
                            color: "#ff313131"
                            position: 0.0793651
                        }
                        GradientStop {
                            color: "#ff333333"
                            position: 0.0952381
                        }
                        GradientStop {
                            color: "#ff353535"
                            position: 0.111111
                        }
                        GradientStop {
                            color: "#ff373737"
                            position: 0.126984
                        }
                        GradientStop {
                            color: "#ff3a3a3a"
                            position: 0.142857
                        }
                        GradientStop {
                            color: "#ff3c3c3c"
                            position: 0.15873
                        }
                        GradientStop {
                            color: "#ff3f3f3f"
                            position: 0.174603
                        }
                        GradientStop {
                            color: "#ff424242"
                            position: 0.190476
                        }
                        GradientStop {
                            color: "#ff444444"
                            position: 0.206349
                        }
                        GradientStop {
                            color: "#ff474747"
                            position: 0.222222
                        }
                        GradientStop {
                            color: "#ff4a4a4a"
                            position: 0.238095
                        }
                        GradientStop {
                            color: "#ff4d4d4d"
                            position: 0.253968
                        }
                        GradientStop {
                            color: "#ff505050"
                            position: 0.269841
                        }
                        GradientStop {
                            color: "#ff545454"
                            position: 0.285714
                        }
                        GradientStop {
                            color: "#ff575757"
                            position: 0.301587
                        }
                        GradientStop {
                            color: "#ff5a5a5a"
                            position: 0.31746
                        }
                        GradientStop {
                            color: "#ff5d5d5d"
                            position: 0.333333
                        }
                        GradientStop {
                            color: "#ff616161"
                            position: 0.349206
                        }
                        GradientStop {
                            color: "#ff646464"
                            position: 0.365079
                        }
                        GradientStop {
                            color: "#ff686868"
                            position: 0.380952
                        }
                        GradientStop {
                            color: "#ff6b6b6b"
                            position: 0.396825
                        }
                        GradientStop {
                            color: "#ff6e6e6e"
                            position: 0.412698
                        }
                        GradientStop {
                            color: "#ff727272"
                            position: 0.428571
                        }
                        GradientStop {
                            color: "#ff767676"
                            position: 0.444444
                        }
                        GradientStop {
                            color: "#ff797979"
                            position: 0.460317
                        }
                        GradientStop {
                            color: "#ff7d7d7d"
                            position: 0.47619
                        }
                        GradientStop {
                            color: "#ff808080"
                            position: 0.492063
                        }
                        GradientStop {
                            color: "#ff848484"
                            position: 0.507937
                        }
                        GradientStop {
                            color: "#ff878787"
                            position: 0.52381
                        }
                        GradientStop {
                            color: "#ff8b8b8b"
                            position: 0.539683
                        }
                        GradientStop {
                            color: "#ff8e8e8e"
                            position: 0.555556
                        }
                        GradientStop {
                            color: "#ff929292"
                            position: 0.571429
                        }
                        GradientStop {
                            color: "#ff969696"
                            position: 0.587302
                        }
                        GradientStop {
                            color: "#ff999999"
                            position: 0.603175
                        }
                        GradientStop {
                            color: "#ff9c9c9c"
                            position: 0.619048
                        }
                        GradientStop {
                            color: "#ffa0a0a0"
                            position: 0.634921
                        }
                        GradientStop {
                            color: "#ffa3a3a3"
                            position: 0.650794
                        }
                        GradientStop {
                            color: "#ffa7a7a7"
                            position: 0.666667
                        }
                        GradientStop {
                            color: "#ffaaaaaa"
                            position: 0.68254
                        }
                        GradientStop {
                            color: "#ffadadad"
                            position: 0.698413
                        }
                        GradientStop {
                            color: "#ffb0b0b0"
                            position: 0.714286
                        }
                        GradientStop {
                            color: "#ffb4b4b4"
                            position: 0.730159
                        }
                        GradientStop {
                            color: "#ffb7b7b7"
                            position: 0.746032
                        }
                        GradientStop {
                            color: "#ffbababa"
                            position: 0.761905
                        }
                        GradientStop {
                            color: "#ffbdbdbd"
                            position: 0.777778
                        }
                        GradientStop {
                            color: "#ffc0c0c0"
                            position: 0.793651
                        }
                        GradientStop {
                            color: "#ffc2c2c2"
                            position: 0.809524
                        }
                        GradientStop {
                            color: "#ffc5c5c5"
                            position: 0.825397
                        }
                        GradientStop {
                            color: "#ffc8c8c8"
                            position: 0.84127
                        }
                        GradientStop {
                            color: "#ffcacaca"
                            position: 0.857143
                        }
                        GradientStop {
                            color: "#ffcdcdcd"
                            position: 0.873016
                        }
                        GradientStop {
                            color: "#ffcfcfcf"
                            position: 0.888889
                        }
                        GradientStop {
                            color: "#ffd1d1d1"
                            position: 0.904762
                        }
                        GradientStop {
                            color: "#ffd3d3d3"
                            position: 0.920635
                        }
                        GradientStop {
                            color: "#ffd5d5d5"
                            position: 0.936508
                        }
                        GradientStop {
                            color: "#ffd7d7d7"
                            position: 0.952381
                        }
                        GradientStop {
                            color: "#ffd9d9d9"
                            position: 0.968254
                        }
                        GradientStop {
                            color: "#ffdbdbdb"
                            position: 0.984127
                        }
                        GradientStop {
                            color: "#ffdcdcdc"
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
            Item {
                height: 82
                width: 82
                x: 59
                y: 59
                Rectangle {
                    color: "#ffc83c28"
                    height: 80
                    radius: 40
                    width: 80
                    x: 1
                    y: 1
                }
            }
        }
        ShaderEffectSource {
            id: _cr_0_src
            anchors.fill: parent
            hideSource: GraphicsInfo.api !== GraphicsInfo.Software
            sourceItem: _adj_src_0
            textureSize: Qt.size(200, 200)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_down
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 0
            property real adjWeight: 1
            property real cell: 4
            property real dirX: 0
            property real dirY: 0
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 1
            property real inH: 200
            property real inW: 200
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 50
            property real outW: 50
            property real radius: 0
            property real sigma: 0
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_src
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_down_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_down
            textureSize: Qt.size(50, 50)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_blurh
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 1
            property real adjWeight: 1
            property real cell: 1
            property real dirX: 1
            property real dirY: 0
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 50
            property real inW: 50
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 50
            property real outW: 50
            property real radius: 201
            property real sigma: 50.1248
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_down_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_blurh_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_blurh
            textureSize: Qt.size(50, 50)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_blurv
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 1
            property real adjWeight: 1
            property real cell: 1
            property real dirX: 0
            property real dirY: 1
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 50
            property real inW: 50
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 50
            property real outW: 50
            property real radius: 201
            property real sigma: 50.1248
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_blurh_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_blurv_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_blurv
            textureSize: Qt.size(50, 50)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_clarity
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 2
            property real adjWeight: 1
            property real cell: 4
            property real dirX: 0
            property real dirY: 0
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 1
            property real inH: 200
            property real inW: 200
            property real lowH: 50
            property real lowW: 50
            property real lumaIn: 0
            property real outH: 200
            property real outW: 200
            property real radius: 0
            property real sigma: 0
            property real strength: 0.4
            property real useWeightMask: 0
            property var aux: _cr_0_blurv_tex
            property var image: _cr_0_src
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_clarity_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_clarity
            textureSize: Qt.size(200, 200)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_dark
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 3
            property real adjWeight: 1
            property real cell: 1
            property real dirX: 0
            property real dirY: 0
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 200
            property real inW: 200
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 200
            property real outW: 200
            property real radius: 0
            property real sigma: 0
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_clarity_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_dark_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_dark
            textureSize: Qt.size(200, 200)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_reduce0
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 4
            property real adjWeight: 1
            property real cell: 8
            property real dirX: 0
            property real dirY: 0
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 200
            property real inW: 200
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 25
            property real outW: 25
            property real radius: 0
            property real sigma: 0
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_dark_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_reduce0_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_reduce0
            textureSize: Qt.size(25, 25)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_reduce1
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 4
            property real adjWeight: 1
            property real cell: 8
            property real dirX: 0
            property real dirY: 0
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 25
            property real inW: 25
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 4
            property real outW: 4
            property real radius: 0
            property real sigma: 0
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_reduce0_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_reduce1_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_reduce1
            textureSize: Qt.size(4, 4)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_reduce2
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 4
            property real adjWeight: 1
            property real cell: 8
            property real dirX: 0
            property real dirY: 0
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 4
            property real inW: 4
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 1
            property real outW: 1
            property real radius: 0
            property real sigma: 0
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_reduce1_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_reduce2_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_reduce2
            textureSize: Qt.size(1, 1)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_rimh
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 1
            property real adjWeight: 1
            property real cell: 1
            property real dirX: 1
            property real dirY: 0
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 200
            property real inW: 200
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 1
            property real outH: 200
            property real outW: 200
            property real radius: 54
            property real sigma: 13.4907
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_clarity_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_rimh_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_rimh
            textureSize: Qt.size(200, 200)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_rimv
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 1
            property real adjWeight: 1
            property real cell: 1
            property real dirX: 0
            property real dirY: 1
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 200
            property real inW: 200
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 200
            property real outW: 200
            property real radius: 54
            property real sigma: 13.4907
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_rimh_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_rimv_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_rimv
            textureSize: Qt.size(200, 200)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_rim
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 5
            property real adjWeight: 1
            property real cell: 1
            property real dirX: 0
            property real dirY: 0
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 200
            property real inW: 200
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 200
            property real outW: 200
            property real radius: 0
            property real sigma: 0
            property real strength: 0.126
            property real useWeightMask: 0
            property var aux: _cr_0_rimv_tex
            property var image: _cr_0_clarity_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_rim_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_rim
            textureSize: Qt.size(200, 200)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_trans
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 6
            property real adjWeight: 1
            property real cell: 1
            property real dirX: 0
            property real dirY: 0
            property real eps: 0
            property real expo: 0.98
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 200
            property real inW: 200
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 200
            property real outW: 200
            property real radius: 0
            property real sigma: 0
            property real strength: 0.547723
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_rim_tex
            property var light: _cr_0_reduce2_tex
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_trans_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_trans
            textureSize: Qt.size(200, 200)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_boxh
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 7
            property real adjWeight: 1
            property real cell: 1
            property real dirX: 1
            property real dirY: 0
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 200
            property real inW: 200
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 200
            property real outW: 200
            property real radius: 20
            property real sigma: 0
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_trans_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_boxh_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_boxh
            textureSize: Qt.size(200, 200)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_boxv
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 7
            property real adjWeight: 1
            property real cell: 1
            property real dirX: 0
            property real dirY: 1
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 200
            property real inW: 200
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 200
            property real outW: 200
            property real radius: 20
            property real sigma: 0
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_boxh_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_boxv_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_boxv
            textureSize: Qt.size(200, 200)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_coef
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 8
            property real adjWeight: 1
            property real cell: 1
            property real dirX: 0
            property real dirY: 0
            property real eps: 0.0007
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 200
            property real inW: 200
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 200
            property real outW: 200
            property real radius: 0
            property real sigma: 0
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_boxv_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_coef_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_coef
            textureSize: Qt.size(200, 200)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_coefh
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 7
            property real adjWeight: 1
            property real cell: 1
            property real dirX: 1
            property real dirY: 0
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 200
            property real inW: 200
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 200
            property real outW: 200
            property real radius: 20
            property real sigma: 0
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_coef_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_coefh_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_coefh
            textureSize: Qt.size(200, 200)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_coefv
            anchors.fill: parent
            blending: false
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 7
            property real adjWeight: 1
            property real cell: 1
            property real dirX: 0
            property real dirY: 1
            property real eps: 0
            property real expo: 0
            property real finalMode: 0
            property real imgPremul: 0
            property real inH: 200
            property real inW: 200
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 200
            property real outW: 200
            property real radius: 20
            property real sigma: 0
            property real strength: 0
            property real useWeightMask: 0
            property var aux: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var image: _cr_0_coefh_tex
            property var light: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var source: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
        ShaderEffectSource {
            id: _cr_0_coefv_tex
            anchors.fill: parent
            format: ShaderEffectSource.RGBA32F
            hideSource: true
            sourceItem: _cr_0_coefv
            textureSize: Qt.size(200, 200)
            visible: false
        }
        ShaderEffect {
            id: _cr_0_final
            anchors.fill: parent
            fragmentShader: "cameraraw.frag.qsb"
            property int crPass: 9
            property real adjWeight: 1
            property real cell: 1
            property real clarity: 50
            property real dehaze: 30
            property real dirX: 0
            property real dirY: 0
            property real eps: 0
            property real expo: 0
            property real finalMode: 1
            property real imgPremul: 0
            property real inH: 200
            property real inW: 200
            property real lowH: 0
            property real lowW: 0
            property real lumaIn: 0
            property real outH: 200
            property real outW: 200
            property real radius: 0
            property real sigma: 0
            property real strength: 0
            property real useWeightMask: 0
            property var aux: _cr_0_coefv_tex
            property var image: _cr_0_rim_tex
            property var light: _cr_0_reduce2_tex
            property var source: _cr_0_src
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            visible: GraphicsInfo.api !== GraphicsInfo.Software
        }
        layer.effect: ShaderEffect {
            fragmentShader: "adjustment.frag.qsb"
            property int adjustmentType: 7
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
            property var curvesLUT: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
            property var weightMask: ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }
        }
    }
}
