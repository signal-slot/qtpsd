import QtQuick
import QtQuick.Layouts

Item {
    height: 240
    width: 300
    Image {
        fillMode: Image.PreserveAspectFit
        height: 240
        source: "images/background.png"
        width: 300
        x: 0
        y: 0
    }
    Item {
        height: 222
        width: 250
        x: 24
        y: 17
        Column {
            anchors.fill: parent
            RowLayout {
                spacing: 0
                width: parent.width
                Text {
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    Layout.leftMargin: 24.2969
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 18
                    horizontalAlignment: Text.AlignLeft
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "A first item long enough to wrap onto a second line"
                    verticalAlignment: Text.AlignBottom
                    wrapMode: Text.WordWrap
                    Rectangle {
                        antialiasing: true
                        color: "#ff000000"
                        height: 3.87
                        radius: 1.935
                        width: 3.87
                        x: -23.0834
                        y: parent.baselineOffset + -8.541
                    }
                }
            }
            RowLayout {
                spacing: 0
                width: parent.width
                Text {
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    Layout.leftMargin: 24.2969
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 18
                    horizontalAlignment: Text.AlignLeft
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "A second item that also wraps inside the box"
                    verticalAlignment: Text.AlignBottom
                    wrapMode: Text.WordWrap
                    Rectangle {
                        antialiasing: true
                        color: "#ff000000"
                        height: 3.87
                        radius: 1.935
                        width: 3.87
                        x: -23.0834
                        y: parent.baselineOffset + -8.541
                    }
                }
            }
            RowLayout {
                spacing: 0
                width: parent.width
                Text {
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    Layout.leftMargin: 24.2969
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 18
                    horizontalAlignment: Text.AlignLeft
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "Short"
                    verticalAlignment: Text.AlignBottom
                    wrapMode: Text.WordWrap
                    Rectangle {
                        antialiasing: true
                        color: "#ff000000"
                        height: 3.87
                        radius: 1.935
                        width: 3.87
                        x: -23.0834
                        y: parent.baselineOffset + -8.541
                    }
                }
            }
        }
    }
}
