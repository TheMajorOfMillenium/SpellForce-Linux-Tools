QT += widgets
CONFIG += c++17
TEMPLATE = app
TARGET = spellforce-fbx-tool

SOURCES += \
    main.cpp \
    converter.cpp \
    sf_formats.cpp \
    fbx_bridge.cpp \
    third_party/ufbx/ufbx.c

HEADERS += \
    converter.h \
    sf_formats.h \
    fbx_bridge.h \
    third_party/ufbx/ufbx.h

RESOURCES += resources.qrc
INCLUDEPATH += .
QMAKE_CXXFLAGS += -Wall -Wextra
