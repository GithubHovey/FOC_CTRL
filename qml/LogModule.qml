import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import FOC_CTRL 1.0

Rectangle {
    id: logModule
    color: "#2D2D30"
    border.width: 1
    border.color: "#464647"

    property alias debugChecked: debugCheckBox.checked
    property alias infoChecked: infoCheckBox.checked
    property alias warningChecked: warningCheckBox.checked
    property alias errorChecked: errorCheckBox.checked
    property alias logText: logContentText.text

    signal logLevelChanged()
    signal clearLogRequested()

    function rebuild() {
        logContentText.text = LogManager.text(debugCheckBox.checked, infoCheckBox.checked,
                                              warningCheckBox.checked, errorCheckBox.checked)
        logContentText.cursorPosition = logContentText.text.length
    }

    Connections {
        target: LogManager
        function onEntryAdded(level, time, message) {
            logModule.rebuild()
        }
        function onCleared() {
            logModule.rebuild()
        }
    }

    Component.onCompleted: {
        rebuild()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 5
        anchors.margins: 10

        // 日志级别选择区域
        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            CheckBox {
                id: debugCheckBox
                text: qsTr("Debug")
                checked: true
                background: Rectangle {
                    color: "transparent"
                }
                indicator: Rectangle {
                    implicitWidth: 20
                    implicitHeight: 20
                    border.width: 2
                    border.color: "#464647"
                    color: parent.checked ? "#3C3C3C" : "transparent"
                }
                contentItem: Text {
                    text: qsTr("Debug")
                    color: "#FFFFFF"
                    verticalAlignment: Text.AlignVCenter
                }
                onCheckedChanged: {
                    logLevelChanged()
                    logModule.rebuild()
                }
            }

            CheckBox {
                id: infoCheckBox
                text: qsTr("Info")
                checked: true
                background: Rectangle {
                    color: "transparent"
                }
                indicator: Rectangle {
                    implicitWidth: 20
                    implicitHeight: 20
                    border.width: 2
                    border.color: "#464647"
                    color: parent.checked ? "#3C3C3C" : "transparent"
                }
                contentItem: Text {
                    text: qsTr("Info")
                    color: "#FFFFFF"
                    verticalAlignment: Text.AlignVCenter
                }
                onCheckedChanged: {
                    logLevelChanged()
                    logModule.rebuild()
                }
            }

            CheckBox {
                id: warningCheckBox
                text: qsTr("Warning")
                checked: true
                background: Rectangle {
                    color: "transparent"
                }
                indicator: Rectangle {
                    implicitWidth: 20
                    implicitHeight: 20
                    border.width: 2
                    border.color: "#464647"
                    color: parent.checked ? "#3C3C3C" : "transparent"
                }
                contentItem: Text {
                    text: qsTr("Warning")
                    color: "#FFFFFF"
                    verticalAlignment: Text.AlignVCenter
                }
                onCheckedChanged: {
                    logLevelChanged()
                    logModule.rebuild()
                }
            }

            CheckBox {
                id: errorCheckBox
                text: qsTr("Error")
                checked: true
                background: Rectangle {
                    color: "transparent"
                }
                indicator: Rectangle {
                    implicitWidth: 20
                    implicitHeight: 20
                    border.width: 2
                    border.color: "#464647"
                    color: parent.checked ? "#3C3C3C" : "transparent"
                }
                contentItem: Text {
                    text: qsTr("Error")
                    color: "#FFFFFF"
                    verticalAlignment: Text.AlignVCenter
                }
                onCheckedChanged: {
                    logLevelChanged()
                    logModule.rebuild()
                }
            }

            Item {
                Layout.fillWidth: true
            }

            Button {
                text: qsTr("清空日志")
                background: Rectangle {
                    color: "#3C3C3C"
                }
                contentItem: Text {
                    text: qsTr("清空日志")
                    color: "#FFFFFF"
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                onClicked: {
                    clearLogRequested()
                    LogManager.clear()
                    logModule.rebuild()
                }
            }
        }

        // 日志显示区域
        Rectangle {
            Layout.fillHeight: true
            Layout.fillWidth: true
            color: "#1E1E1E"
            border.width: 1
            border.color: "#464647"

            ScrollView {
                anchors.fill: parent
                anchors.margins: 5

                TextArea {
                    id: logContentText
                    text: ""
                    color: "#CCCCCC"
                    readOnly: true
                    wrapMode: TextArea.WrapAnywhere
                    selectByMouse: true
                    font.family: "Consolas, Monaco, monospace"
                    font.pixelSize: 12
                    background: Rectangle {
                        color: "transparent"
                    }
                }
            }
        }
    }
}
