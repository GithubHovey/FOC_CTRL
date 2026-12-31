import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import FOC_CTRL 1.0

Rectangle {
    id: motorModeControlModule
    color: "#2D2D30"
    border.width: 1
    border.color: "#464647"
    radius: 5

    // 使用FOC_CTRL模块中的MotorModeControlManager单例
    property var motorModeManager: MotorModeControlManager

    // 前端属性别名
    property alias controlMode: controlModeComboBox.currentText
    property alias parameterValue: parameterTextField.text
    property bool isEnabled: motorModeManager.isEnabled

    signal enableToggled()
    signal parameterChanged(real value)

    function isPositionMode() {
        return motorModeManager.currentMode === 2
    }

    function unitLabel() {
        switch (motorModeManager.currentMode) {
        case 0: return "mA"      // 力矩：int16 mA
        case 1: return "RPM"     // 速度：int16 RPM
        case 2: return "°"       // 位置：int16 × 0.1°
        default: return ""
        }
    }

    function formatValue(v) {
        return isPositionMode() ? v.toFixed(1) : v.toFixed(0)
    }

    function getCurrentParameterValue() {
        switch (motorModeManager.currentMode) {
        case 0: return motorModeManager.torqueParameter
        case 1: return motorModeManager.speedParameter
        case 2: return motorModeManager.positionParameter
        default: return motorModeManager.parameterValue
        }
    }

    function getCurrentParameterRange() {
        switch (motorModeManager.currentMode) {
        case 0: return { from: -3000, to: 3000 }
        case 1: return { from: -3000, to: 3000 }
        case 2: return { from: -360, to: 360 }
        default: return { from: 0, to: 100 }
        }
    }

    function applyParameter(value) {
        var v = Number(value)
        if (isNaN(v))
            return
        // 这些 setter 不是 Q_INVOKABLE，必须通过 Q_PROPERTY 赋值（会调用对应 WRITE 方法）
        switch (motorModeManager.currentMode) {
        case 0: motorModeManager.torqueParameter = v; break
        case 1: motorModeManager.speedParameter = v; break
        case 2: motorModeManager.positionParameter = v; break
        default: motorModeManager.parameterValue = v; break
        }
    }

    // 把输入框当前文本提交到后端（非法/空文本返回 false）
    function commitParameterText() {
        var t = parameterTextField.text.trim()
        if (t === "" || t === "-" || isNaN(Number(t)))
            return false
        applyParameter(Number(t))
        return true
    }

    // 后端数值 -> 输入框/滑块同步（输入框聚焦编辑时不覆盖正在输入的文本）
    function syncDisplay() {
        var val = getCurrentParameterValue()
        if (!parameterTextField.activeFocus) {
            var txt = formatValue(val)
            if (parameterTextField.text !== txt) {
                parameterTextField.text = txt
            }
        }
        if (Math.abs(parameterSlider.value - val) > 0.001) {
            parameterSlider.value = val
        }
    }

    Component.onCompleted: {
        syncDisplay()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 5
        anchors.margins: 10

        Text {
            text: qsTr("电机模式控制")
            color: "#FFFFFF"
            font.pixelSize: 16
            font.bold: true
        }

        // 模式选择区域
        RowLayout {
            Layout.fillWidth: true
            spacing: 5

            ComboBox {
                id: controlModeComboBox
                model: ["力矩模式", "速度模式", "位置模式"]
                Layout.fillWidth: true
                background: Rectangle {
                    color: "#3C3C3C"
                    border.width: 1
                    border.color: "#464647"
                }
                contentItem: Text {
                    text: controlModeComboBox.displayText
                    color: '#e7d8d8'
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                }
                onActivated: {
                    // 将选择的模式设置到后端管理器（后端会发送 0x05 并自动取消使能）
                    motorModeManager.setModeFromString(currentText)
                    syncDisplay()
                }
                Component.onCompleted: {
                    motorModeManager.setModeFromString(currentText)
                }
            }

            Button {
                id: enableButton
                objectName: "enableButton"
                implicitWidth: 32
                implicitHeight: 32
                background: Rectangle {
                    color: motorModeManager.isEnabled ? "#2ECC71" : "#3498DB"
                    radius: 5
                }
                contentItem: Item {
                    anchors.fill: parent

                    // 播放图标（三角形）
                    Rectangle {
                        id: playIcon
                        anchors.centerIn: parent
                        width: 16
                        height: 16
                        visible: !motorModeManager.isEnabled
                        color: "transparent"

                        Canvas {
                            anchors.fill: parent
                            onPaint: {
                                var ctx = getContext("2d")
                                ctx.clearRect(0, 0, width, height)
                                ctx.fillStyle = "#FFFFFF"
                                ctx.beginPath()
                                ctx.moveTo(4, 4)
                                ctx.lineTo(12, 8)
                                ctx.lineTo(4, 12)
                                ctx.closePath()
                                ctx.fill()
                            }
                        }
                    }

                    // 暂停图标（两条竖线）
                    Rectangle {
                        id: pauseIcon
                        anchors.centerIn: parent
                        width: 16
                        height: 16
                        visible: motorModeManager.isEnabled
                        color: "transparent"

                        Canvas {
                            anchors.fill: parent
                            onPaint: {
                                var ctx = getContext("2d")
                                ctx.clearRect(0, 0, width, height)
                                ctx.fillStyle = "#FFFFFF"
                                ctx.fillRect(4, 4, 2, 8)
                                ctx.fillRect(10, 4, 2, 8)
                            }
                        }
                    }
                }
                onClicked: {
                    // 只做两件事：提交输入框当前数值、切换使能（不在点击事件里改输入框/滑块）
                    commitParameterText()
                    motorModeManager.toggleEnable()
                    enableToggled()
                    playIcon.children[0].requestPaint()
                    pauseIcon.children[0].requestPaint()
                }
            }
        }

        // 参数调节区域
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 5

            RowLayout {
                Layout.fillWidth: true
                spacing: 5

                Text {
                    text: qsTr("参数值：")
                    color: "#FFFFFF"
                    Layout.alignment: Qt.AlignVCenter
                }

                TextField {
                    id: parameterTextField
                    objectName: "parameterTextField"
                    Layout.fillWidth: true
                    text: ""
                    horizontalAlignment: TextInput.AlignHCenter
                    background: Rectangle {
                        color: "#3C3C3C"
                        border.width: 1
                        border.color: "#464647"
                    }
                    color: "#FFFFFF"

                    // 用户输入时实时写入后端（非法中间态如空/- 先跳过）
                    onTextEdited: {
                        var t = text.trim()
                        if (t !== "" && t !== "-" && !isNaN(Number(t))) {
                            applyParameter(Number(t))
                        }
                    }
                    onEditingFinished: {
                        commitParameterText()
                        syncDisplay()
                    }
                    onAccepted: {
                        commitParameterText()
                        syncDisplay()
                    }
                }

                Text {
                    id: unitText
                    objectName: "unitText"
                    text: unitLabel()
                    color: "#CCCCCC"
                    Layout.alignment: Qt.AlignVCenter
                    Layout.preferredWidth: 32
                }
            }

            Slider {
                id: parameterSlider
                objectName: "parameterSlider"
                Layout.fillWidth: true
                Layout.preferredHeight: 30
                from: getCurrentParameterRange().from
                to: getCurrentParameterRange().to
                stepSize: isPositionMode() ? 0.1 : 1
                value: 0
                live: true

                background: Rectangle {
                    implicitHeight: 6
                    color: "#3C3C3C"
                    border.width: 1
                    border.color: "#464647"
                    radius: 3

                    Rectangle {
                        width: parameterSlider.visualPosition * parent.width
                        height: parent.height
                        color: "#3498DB"
                        radius: 3
                    }
                }

                handle: Rectangle {
                    x: parameterSlider.visualPosition * (parameterSlider.width - width)
                    y: (parameterSlider.height - height) / 2
                    implicitWidth: 20
                    implicitHeight: 20
                    radius: 10
                    color: parameterSlider.pressed ? "#F1C40F" : "#FFFFFF"
                    border.color: "#464647"
                    border.width: 2
                }

                onValueChanged: {
                    // 滑块变化时同步输入框显示（输入框聚焦编辑时不覆盖用户输入）
                    if (!parameterTextField.activeFocus) {
                        var v = isPositionMode() ? value.toFixed(1) : Math.round(value).toString()
                        if (parameterTextField.text !== v) {
                            parameterTextField.text = v
                        }
                    }
                }

                onMoved: {
                    // 拖动滑块时实时写入后端
                    applyParameter(isPositionMode() ? Math.round(value * 10) / 10 : Math.round(value))
                }
            }
        }
    }

    Connections {
        target: motorModeManager
        function onCurrentModeChanged() {
            syncDisplay()
        }
        function onTorqueParameterChanged() {
            if (motorModeManager.currentMode === 0) syncDisplay()
        }
        function onSpeedParameterChanged() {
            if (motorModeManager.currentMode === 1) syncDisplay()
        }
        function onPositionParameterChanged() {
            if (motorModeManager.currentMode === 2) syncDisplay()
        }
    }
}
