TEMPLATE = app
TARGET = core-tests
CONFIG += console c++17
CONFIG -= qt app_bundle
SOURCES += core_tests.cpp ../audio.cpp ../concealment.cpp
HEADERS += ../audio.h ../concealment.h
