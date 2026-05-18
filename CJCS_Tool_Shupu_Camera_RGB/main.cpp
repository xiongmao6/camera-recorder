#include "camera_recorder.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    CameraRecorder w;
    w.show();
    return a.exec();
}
