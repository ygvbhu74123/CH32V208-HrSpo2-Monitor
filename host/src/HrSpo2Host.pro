# qmake 工程（Qt 5.12+ / Qt 6 均可用）
QT       += core gui widgets serialport sql
CONFIG   += c++17
TARGET    = HrSpo2Host
TEMPLATE  = app

SOURCES += main.cpp \
           mainwindow.cpp \
           protocol.cpp \
           serialmanager.cpp \
           dbmanager.cpp \
           waveformwidget.cpp

HEADERS += mainwindow.h \
           uitheme.h \
           protocol.h \
           serialmanager.h \
           dbmanager.h \
           waveformwidget.h

DISTFILES += schema.sql

# 说明：schema.sql 为可选。若构建目录里没有它，DbManager 会用内嵌 DDL 建表，
# 因此不需要 POST_LINK 拷贝步骤。
