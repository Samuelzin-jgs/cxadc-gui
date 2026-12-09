QT += core gui widgets
CONFIG += c++17 release
TARGET = cxadc-gui
TEMPLATE = app

SOURCES += main.cpp mainwindow.cpp reader.cpp sysfs.cpp
HEADERS += mainwindow.h reader.h sysfs.h plots.h

target.path = /usr/local/bin
INSTALLS += target
