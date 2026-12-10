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
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 18
                    horizontalAlignment: Text.AlignLeft
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "Measure the flour and sugar into a bowl"
                    verticalAlignment: Text.AlignBottom
                    wrapMode: Text.WordWrap
                }
            }
            RowLayout {
                spacing: 0
                width: parent.width
                Text {
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 18
                    horizontalAlignment: Text.AlignLeft
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "Stir until everything is combined"
                    verticalAlignment: Text.AlignBottom
                    wrapMode: Text.WordWrap
                }
            }
            RowLayout {
                spacing: 0
                width: parent.width
                Text {
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    color: "#ff000000"
                    font.family: "Roboto"
                    font.pixelSize: 18
                    horizontalAlignment: Text.AlignLeft
                    renderType: Text.NativeRendering
                    style: Text.Raised
                    styleColor: "transparent"
                    text: "Bake"
                    verticalAlignment: Text.AlignBottom
                    wrapMode: Text.WordWrap
                }
            }
        }
    }
}
