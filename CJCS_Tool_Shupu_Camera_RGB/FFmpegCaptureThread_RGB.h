#pragma once

#include <QThread>
#include <QImage>
#include <QString>
#include <QMutex>
#include <QAtomicInt>
#include <QElapsedTimer>
#include <memory>
#include <opencv2/opencv.hpp>

class VideoWriterThread;

class FFmpegCaptureThread_RGB : public QThread {
    Q_OBJECT

public:
    FFmpegCaptureThread_RGB();
    ~FFmpegCaptureThread_RGB();
    void stop();

    void setDeviceName(const QString& _deviceName);
    void setFlipCode(int _flipCode);
    void setResolution(const QString& res);

    int getFrameWidth();
    int getFrameHeight();

    void setWriterThread(std::shared_ptr<VideoWriterThread> wt);
    void setSaveState(bool saving);
    void resetFrameCount();

    int getActualFps() const { return actualFps; }

signals:
    void frameCaptured_rgb(cv::Mat image);
    void requestRollover();

protected:
    void run() override;

private:
    QString deviceName;
    QString resolution;
    int flipCode = -1;
    bool running = true;
    QMutex mutex;
    int width;
    int height;

    std::shared_ptr<VideoWriterThread> writerThread;
    QAtomicInt saveState;
    int frameCount = 0;
    int actualFps = 30;  // 从相机实际协商的帧率检测
    int targetFrames = 30 * 300;

    QElapsedTimer displayTimer;
};
