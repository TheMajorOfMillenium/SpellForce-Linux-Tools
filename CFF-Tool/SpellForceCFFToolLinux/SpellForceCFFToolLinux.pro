QT += widgets
CONFIG += c++17
TEMPLATE = app
TARGET = spellforce-cff-tool
SOURCES += main.cpp cff.cpp
HEADERS += cff.h
RESOURCES += resources.qrc
QMAKE_CXXFLAGS += -Wall -Wextra
