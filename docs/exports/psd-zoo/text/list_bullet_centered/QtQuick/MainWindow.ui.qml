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
        height: 91
        width: 87
        x: 120
        y: 34
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.horizontalCenterOffset: 13.1953
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "One"
                y: 26 - baselineOffset
                Rectangle {
                    antialiasing: true
                    color: "#ff000000"
                    height: 5.16
                    radius: 2.58
                    width: 5.16
                    x: -24.7753
                    y: parent.baselineOffset + -11.388
                }
            }
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.horizontalCenterOffset: 13.1953
            y: 28.8
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Two"
                y: 26 - baselineOffset
                Rectangle {
                    antialiasing: true
                    color: "#ff000000"
                    height: 5.16
                    radius: 2.58
                    width: 5.16
                    x: -24.7753
                    y: parent.baselineOffset + -11.388
                }
            }
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.horizontalCenterOffset: 13.1953
            y: 57.6
            Text {
                color: "#ff000000"
                font.family: "Roboto"
                font.pixelSize: 24
                renderType: Text.NativeRendering
                style: Text.Raised
                styleColor: "transparent"
                text: "Three"
                y: 26 - baselineOffset
                Rectangle {
                    antialiasing: true
                    color: "#ff000000"
                    height: 5.16
                    radius: 2.58
                    width: 5.16
                    x: -24.7753
                    y: parent.baselineOffset + -11.388
                }
            }
        }
    }
}
