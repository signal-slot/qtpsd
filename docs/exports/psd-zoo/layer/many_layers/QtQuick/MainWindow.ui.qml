import QtQuick

Item {
    height: 300
    width: 300
    Image {
        fillMode: Image.PreserveAspectFit
        height: 300
        source: "images/background.png"
        width: 300
        x: 0
        y: 0
    }
    Text {
        color: "#ffff0000"
        font.family: "Roboto"
        font.pixelSize: 14
        height: 19
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Layer 1"
        verticalAlignment: Text.AlignBottom
        width: 45
        x: 10
        y: 5
    }
    Text {
        color: "#ff00ff00"
        font.family: "Roboto"
        font.pixelSize: 14
        height: 19
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Layer 2"
        verticalAlignment: Text.AlignBottom
        width: 45
        x: 10
        y: 30
    }
    Text {
        color: "#ff0000ff"
        font.family: "Roboto"
        font.pixelSize: 14
        height: 19
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Layer 3"
        verticalAlignment: Text.AlignBottom
        width: 45
        x: 10
        y: 55
    }
    Text {
        color: "#ffff8000"
        font.family: "Roboto"
        font.pixelSize: 14
        height: 19
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Layer 4"
        verticalAlignment: Text.AlignBottom
        width: 45
        x: 10
        y: 80
    }
    Text {
        color: "#ff8000ff"
        font.family: "Roboto"
        font.pixelSize: 14
        height: 19
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Layer 5"
        verticalAlignment: Text.AlignBottom
        width: 45
        x: 10
        y: 105
    }
    Text {
        color: "#ff008080"
        font.family: "Roboto"
        font.pixelSize: 14
        height: 19
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Layer 6"
        verticalAlignment: Text.AlignBottom
        width: 45
        x: 10
        y: 130
    }
    Text {
        color: "#ff808000"
        font.family: "Roboto"
        font.pixelSize: 14
        height: 19
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Layer 7"
        verticalAlignment: Text.AlignBottom
        width: 45
        x: 10
        y: 155
    }
    Text {
        color: "#ff404040"
        font.family: "Roboto"
        font.pixelSize: 14
        height: 19
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Layer 8"
        verticalAlignment: Text.AlignBottom
        width: 45
        x: 10
        y: 180
    }
    Text {
        color: "#ffc000c0"
        font.family: "Roboto"
        font.pixelSize: 14
        height: 19
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Layer 9"
        verticalAlignment: Text.AlignBottom
        width: 45
        x: 10
        y: 205
    }
    Text {
        color: "#ff00c000"
        font.family: "Roboto"
        font.pixelSize: 14
        height: 19
        horizontalAlignment: Text.AlignLeft
        renderType: Text.NativeRendering
        style: Text.Raised
        styleColor: "transparent"
        text: "Layer 10"
        verticalAlignment: Text.AlignBottom
        width: 53
        x: 10
        y: 230
    }
}
