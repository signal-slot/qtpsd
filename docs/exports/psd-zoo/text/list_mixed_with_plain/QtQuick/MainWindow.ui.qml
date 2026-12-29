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
    Item {
        height: 99
        width: 84
        x: 45
        y: 29
        Row {
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Steps"
                y: 21 - baselineOffset
            }
        }
        Row {
            x: 34
            y: 24
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Mix"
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
            x: 34
            y: 48
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 20
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Bake"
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
                text: "Serve"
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
