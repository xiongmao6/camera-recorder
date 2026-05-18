#ifndef CAMERA_RECORDER_H
#define CAMERA_RECORDER_H

#include <QMainWindow>
#include <QTimer>
#include <QProcess>
#include <QRegularExpression>
#include <QMessageBox>
#include <QDateTime>
#include <QFileDialog>
#include <QDebug>
#include <QThread>
#include <QCoreApplication>
#include <opencv2/opencv.hpp>
#include "FFmpegCaptureThread_RGB.h"
#include "VideoWriterThread.h"

QT_BEGIN_NAMESPACE
namespace Ui { class CameraRecorder; }
QT_END_NAMESPACE

class CameraRecorder : public QMainWindow
{
    Q_OBJECT

public:
    CameraRecorder(QWidget *parent = nullptr);
    ~CameraRecorder();

private slots:
    void on_pushButton_openCam_clicked();
    void on_pushButton_save_clicked();
    void onCameraSettingChanged();
    void updateFrame_rgb(cv::Mat frame);
    void onFlipSettingChanged();
    void onResolutionSettingChanged();
    void rolloverSave();
    void showStatusMessage(const QString &msg);

private:
    Ui::CameraRecorder *ui;

    bool camerasRunning = false;
    bool isSave = false;
    int recordSeconds = 0;
    QString savePath;
    QString savePath_;
    QString currentVideoPath;

    FFmpegCaptureThread_RGB* capThread_rgb = nullptr;
    std::shared_ptr<VideoWriterThread> writerThread;
    QTimer* countdownTimer = nullptr;

    void startCameraThreads();
    void stopCameraThreads();
    QImage Mat2QImage(cv::Mat& image);
    QStringList getCameraDevices();
};
#endif // CAMERA_RECORDER_H
