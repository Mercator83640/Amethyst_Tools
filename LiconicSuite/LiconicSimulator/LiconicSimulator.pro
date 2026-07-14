QT       += core gui serialport

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

TARGET   = LiconicSimulator
TEMPLATE = app
CONFIG  += c++11

SOURCES += \
    main.cpp \
    simwindow.cpp \
    storeximulator.cpp

HEADERS += \
    simwindow.h \
    storeximulator.h
