import QtQuick

Item {
    height: 200
    width: 300
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        source: "images/background.png"
        width: 300
        x: 0
        y: 0
    }
    Text {
        color: "#ff000000"
        font.family: "Roboto"
        font.pixelSize: 30
        height: 39
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Faux Italic"
        verticalAlignment: Text.AlignBottom
        width: 137
        x: 20
        y: 69
        transform: Matrix4x4 {
            matrix: Qt.matrix4x4(1, -0.25, 0, 8, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
        }
    }
}
