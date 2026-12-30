cmake_minimum_required(VERSION 3.16)
project(HrSpo2Host LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets SerialPort Sql)

qt_add_executable(HrSpo2Host
    main.cpp
    mainwindow.cpp
    protocol.cpp
    serialmanager.cpp
    dbmanager.cpp
    waveformwidget.cpp
    mainwindow.h
    uitheme.h
    protocol.h
    serialmanager.h
    dbmanager.h
    waveformwidget.h
)

target_link_libraries(HrSpo2Host PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::SerialPort
    Qt6::Sql
)

# 运行时需要 schema.sql 与可执行文件同目录（DbManager 会读取它建表）
add_custom_command(TARGET HrSpo2Host POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_CURRENT_SOURCE_DIR}/schema.sql
            $<TARGET_FILE_DIR:HrSpo2Host>/schema.sql
)
