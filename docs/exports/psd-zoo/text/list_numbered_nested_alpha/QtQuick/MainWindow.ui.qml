import QtQuick

Item {
    height: 220
    width: 300
    Image {
        fillMode: Image.PreserveAspectFit
        height: 220
        source: "images/background.png"
        width: 300
        x: 0
        y: 0
    }
    Item {
        height: 123
        width: 116
        x: 30
        y: 23
        Row {
            x: 34
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Plan"
                y: 21 - baselineOffset
                Text {
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 20
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "1."
                    x: -34
                    y: parent.baselineOffset - baselineOffset
                }
            }
        }
        Row {
            x: 52
            y: 24
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Draft"
                y: 21 - baselineOffset
                Text {
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 20
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "1."
                    x: -34
                    y: parent.baselineOffset - baselineOffset
                }
            }
        }
        Row {
            x: 52
            y: 48
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Review"
                y: 21 - baselineOffset
                Text {
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 20
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "2."
                    x: -34
                    y: parent.baselineOffset - baselineOffset
                }
            }
        }
        Row {
            x: 34
            y: 72
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Build"
                y: 21 - baselineOffset
                Text {
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 20
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "2."
                    x: -34
                    y: parent.baselineOffset - baselineOffset
                }
            }
        }
        Row {
            x: 34
            y: 96
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Ship"
                y: 21 - baselineOffset
                Text {
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 20
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "3."
                    x: -34
                    y: parent.baselineOffset - baselineOffset
                }
            }
        }
    }
}
