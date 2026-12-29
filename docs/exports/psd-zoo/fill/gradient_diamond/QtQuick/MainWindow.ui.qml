import QtQuick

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
        height: 200
        width: 200
        x: 0
        y: 0
        ShaderEffect {
            anchors.fill: parent
            fragmentShader: "diamond.frag.qsb"
            property real centerX: 100
            property real centerY: 100
            property real cosA: 1
            property real coverage: 0
            property real dither: 0
            property real docH: 200
            property real docW: 200
            property real extent: 100
            property real lutSize: 1024
            property real sinA: 0
            property var lut: _diamond_0_lut
            property var source: _diamond_0_lut
            Image {
                id: _diamond_0_lut
                smooth: false
                source: "images/diamond_gradient_diamond_lut.png"
                visible: false
            }
        }
    }
}
