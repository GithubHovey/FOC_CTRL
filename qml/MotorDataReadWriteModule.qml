import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import FOC_CTRL 1.0

Rectangle {
    id: motorDataReadWriteModule
    color: "#2D2D30"
    border.width: 1
    border.color: "#464647"
    radius: 5

    property alias dataId: dataIdComboBox.currentText
    property alias dataType: dataTypeComboBox.currentText
    property alias dataValue: dataValueTextField.text
    property alias resultText: resultText.text

    signal readDataRequested()
    signal writeDataRequested()

    function hexId(id) {
        var h = id.toString(16).toUpperCase()
        if (h.length < 2) h = "0" + h
        return "0x" + h
    }

    function makeItem(id, name, type) {
        return { id: id, name: name, autoType: type, label: hexId(id) + "  " + name + " (" + type + ")" }
    }

    readonly property var dataItems: [
        makeItem(0x10, "U相电流目标值", "float"),
        makeItem(0x11, "U相电流当前值", "float"),
        makeItem(0x12, "V相电流目标值", "float"),
        makeItem(0x13, "V相电流当前值", "float"),
        makeItem(0x14, "W相电流目标值", "float"),
        makeItem(0x15, "W相电流当前值", "float"),
        makeItem(0x16, "转速目标值", "float"),
        makeItem(0x17, "转速当前值", "float"),
        makeItem(0x18, "Q轴电压目标值", "float"),
        makeItem(0x19, "Q轴电压当前值", "float"),
        makeItem(0x1A, "D轴电压目标值", "float"),
        makeItem(0x1B, "D轴电压当前值", "float"),
        makeItem(0x1C, "最大电流限制", "float"),
        makeItem(0x1D, "母线电压", "float"),
        makeItem(0x1E, "极对数", "uint8"),
        makeItem(0x1F, "电角度目标值", "float"),
        makeItem(0x20, "电角度当前值", "float"),
        makeItem(0x21, "机械角度目标值", "float"),
        makeItem(0x22, "机械角度当前值", "float"),
        makeItem(0x23, "控制模式", "uint8"),
        makeItem(0x24, "接口模式", "uint8"),
        makeItem(0x25, "工作状态", "uint8"),
        makeItem(0x26, "力矩Kp", "float"),
        makeItem(0x27, "力矩Ki", "float"),
        makeItem(0x28, "力矩Kd", "float"),
        makeItem(0x29, "速度Kp", "float"),
        makeItem(0x2A, "速度Ki", "float"),
        makeItem(0x2B, "速度Kd", "float"),
        makeItem(0x2C, "位置Kp", "float"),
        makeItem(0x2D, "位置Ki", "float"),
        makeItem(0x2E, "位置Kd", "float"),
        makeItem(0x2F, "电流环执行时间", "uint32"),
        makeItem(0x30, "CAN ID", "uint32"),
        makeItem(0x31, "机械零位角度", "float"),
        makeItem(0x32, "霍尔X轴偏置", "uint16"),
        makeItem(0x33, "霍尔Y轴偏置", "uint16"),
        makeItem(0x34, "霍尔校准状态", "uint8"),
        makeItem(0x35, "速度环执行时间", "uint32"),
        makeItem(0x36, "位置环执行时间", "uint32")
    ]

    function currentItem() {
        if (dataIdComboBox.currentIndex < 0 || dataIdComboBox.currentIndex >= dataItems.length)
            return null
        return dataItems[dataIdComboBox.currentIndex]
    }

    Connections {
        target: SerialCommManager

        function onReadDataResult(dataId, type, value, formatted) {
            var item = currentItem()
            if (item && dataId === item.id) {
                resultText.text = "读取成功: " + item.name + " = " + formatted + "  [" + type + "]"
            }
        }

        function onWriteDataResult(dataId, value, formatted) {
            var item = currentItem()
            if (item && dataId === item.id) {
                resultText.text = "写入应答: " + item.name + " 回显值 = " + formatted
            }
        }

        function onConnectionStateChanged() {
            if (!SerialCommManager.isConnected) {
                resultText.text = "串口已断开"
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 5
        anchors.margins: 10

        Text {
            text: qsTr("电机变量读写")
            color: "#FFFFFF"
            font.pixelSize: 16
            font.bold: true
        }

        // 数据ID选择区域
        ComboBox {
            id: dataIdComboBox
            Layout.fillWidth: true
            model: dataItems
            textRole: "label"
            background: Rectangle {
                color: "#3C3C3C"
                border.width: 1
                border.color: "#464647"
            }
            contentItem: Text {
                text: dataIdComboBox.displayText
                color: "#FFFFFF"
                horizontalAlignment: Text.AlignLeft
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
                leftPadding: 6
            }
        }

        // 数据类型选择区域
        ComboBox {
            id: dataTypeComboBox
            Layout.fillWidth: true
            model: ["auto", "float", "int", "short"]
            currentIndex: 0
            background: Rectangle {
                color: "#3C3C3C"
                border.width: 1
                border.color: "#464647"
            }
            contentItem: Text {
                text: dataTypeComboBox.displayText
                color: "#FFFFFF"
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
        }

        // 数值输入区域
        TextField {
            id: dataValueTextField
            Layout.fillWidth: true
            placeholderText: qsTr("输入数值（写入值，按 float 编码）")
            background: Rectangle {
                color: "#3C3C3C"
                border.width: 1
                border.color: "#464647"
            }
            color: "#FFFFFF"
        }

        // 操作按钮区域
        RowLayout {
            Layout.fillWidth: true
            spacing: 5

            Button {
                id: readButton
                text: qsTr("读取")
                Layout.fillWidth: true
                background: Rectangle {
                    color: readButton.pressed ? "#1066CC" : "#3C3C3C"
                }
                contentItem: Text {
                    text: qsTr("读取")
                    color: "#FFFFFF"
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                onClicked: {
                    readDataRequested()
                    var item = currentItem()
                    if (!item)
                        return
                    if (!SerialCommManager.isConnected) {
                        resultText.text = "读取失败: 串口未连接"
                        return
                    }
                    if (SerialCommManager.requestReadDataTyped(item.id, dataTypeComboBox.currentText)) {
                        resultText.text = "已发送读取请求: " + item.label + "，等待应答..."
                    } else {
                        resultText.text = "读取请求发送失败"
                    }
                }
            }

            Button {
                id: writeButton
                text: qsTr("写入")
                Layout.fillWidth: true
                background: Rectangle {
                    color: writeButton.pressed ? "#1066CC" : "#3C3C3C"
                }
                contentItem: Text {
                    text: qsTr("写入")
                    color: "#FFFFFF"
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                onClicked: {
                    writeDataRequested()
                    var item = currentItem()
                    if (!item)
                        return
                    if (!SerialCommManager.isConnected) {
                        resultText.text = "写入失败: 串口未连接"
                        return
                    }
                    var text = dataValueTextField.text.trim()
                    var value = Number(text)
                    if (text === "" || isNaN(value)) {
                        resultText.text = "写入失败: 请输入有效数值"
                        return
                    }
                    if (SerialCommManager.requestWriteData(item.id, value)) {
                        resultText.text = "已发送写入请求: " + item.label + " = " + value + "，等待应答..."
                    } else {
                        resultText.text = "写入请求发送失败"
                    }
                }
            }
        }

        // 结果显示区域
        Text {
            id: resultText
            text: qsTr("操作结果将显示在这里")
            color: "#CCCCCC"
            font.pixelSize: 11
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
        }
    }
}
