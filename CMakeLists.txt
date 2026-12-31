cmake_minimum_required(VERSION 3.16)

project(FOC_CTRL VERSION 0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Quick QuickControls2 Qml Charts SerialPort Test)

qt_standard_project_setup(REQUIRES 6.8)

set(FOC_CTRL_CORE_SOURCES
    serial_transport.h
    serial_transport.cpp
    serial_communication_manager.h
    serial_communication_manager.cpp
    command_control_manager.h
    command_control_manager.cpp
    foc_chart_manager.h
    foc_chart_manager.cpp
    motor_mode_control_manager.h
    motor_mode_control_manager.cpp
    log_manager.h
    log_manager.cpp
    ringbuf.h
    ringbuf.c
)

qt_add_executable(appFOC_CTRL
    main.cpp
)

qt_add_qml_module(appFOC_CTRL
    URI FOC_CTRL
    VERSION 1.0
    QML_FILES
        Main.qml
        qml/SerialCommunicationModule.qml
        qml/FOCChartModule.qml
        qml/MotorModeControlModule.qml
        qml/MotorDataReadWriteModule.qml
        qml/LogModule.qml
        qml/CommandControlModule.qml
    SOURCES
        ${FOC_CTRL_CORE_SOURCES}
)

# Qt for iOS sets MACOSX_BUNDLE_GUI_IDENTIFIER automatically since Qt 6.1.
set_target_properties(appFOC_CTRL PROPERTIES
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
)

target_link_libraries(appFOC_CTRL
    PRIVATE Qt6::Quick Qt6::QuickControls2 Qt6::Charts Qt6::SerialPort
)

include(GNUInstallDirs)
install(TARGETS appFOC_CTRL
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

# ---------------- 自动化测试（进程内模拟电机串口） ----------------
option(FOC_CTRL_BUILD_TESTS "Build FOC_CTRL automated tests" ON)
if(FOC_CTRL_BUILD_TESTS)
    enable_testing()
    qt_add_executable(tst_foc_ctrl
        tests/tst_foc_ctrl.cpp
        ${FOC_CTRL_CORE_SOURCES}
    )
    target_include_directories(tst_foc_ctrl PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(tst_foc_ctrl PRIVATE Qt6::Test Qt6::SerialPort Qt6::Gui)
    add_test(NAME tst_foc_ctrl COMMAND tst_foc_ctrl)

    # QML 界面交互测试（模拟输入数值 + 点击使能按钮，验证真实点击逻辑）
    qt_add_executable(tst_foc_qml
        tests/tst_foc_qml.cpp
        ${FOC_CTRL_CORE_SOURCES}
    )
    target_compile_definitions(tst_foc_qml PRIVATE FOC_CTRL_SRC_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_include_directories(tst_foc_qml PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(tst_foc_qml PRIVATE Qt6::Test Qt6::SerialPort Qt6::Gui Qt6::Quick Qt6::QuickControls2 Qt6::Qml)
    add_test(NAME tst_foc_qml COMMAND tst_foc_qml)
endif()
