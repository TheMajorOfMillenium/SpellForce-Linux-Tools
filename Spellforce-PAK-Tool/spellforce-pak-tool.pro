QT += core gui widgets concurrent
CONFIG += c++17
TEMPLATE = app
TARGET = spellforce-pak-tool

SOURCES += main.cpp
RESOURCES += resources.qrc

QMAKE_CXXFLAGS += -Wall -Wextra
