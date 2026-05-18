QT += core gui widgets concurrent multimedia

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

CONFIG += c++11 link_pkgconfig

PKGCONFIG += gstreamer-1.0

# You can make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

# 请根据实际环境修改以下路径
# INCLUDEPATH += $$PWD/third_party/SoModelLoader/
# INCLUDEPATH += /usr/include/opencv4/
# INCLUDEPATH += /usr/include/aarch64-linux-gnu

# LIBS += $$PWD/third_party/SoModelLoader/libCJCS_Sdk_Common_QtFunction_rk3588_V3.1.1.so
# LIBS += /usr/lib/aarch64-linux-gnu/libopencv_*.so

# 使用 pkg-config 自动检测（推荐）
CONFIG += link_pkgconfig
PKGCONFIG += opencv4

SOURCES += \
    FFmpegCaptureThread_RGB.cpp \
    VideoWriterThread.cpp \
    main.cpp \
    camera_recorder.cpp

HEADERS += \
    FFmpegCaptureThread_RGB.h \
    VideoWriterThread.h \
    camera_recorder.h \
    CJCS_Sdk_Common_QtFunction.h

FORMS += \
    camera_recorder.ui


# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target
