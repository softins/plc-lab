QT += core gui widgets multimedia

TEMPLATE = app
TARGET = plc-lab
CONFIG += c++17
CONFIG -= app_bundle

SOURCES += main.cpp \
           mainwindow.cpp \
           audio.cpp \
           concealment.cpp

HEADERS += mainwindow.h \
           audio.h \
           concealment.h
