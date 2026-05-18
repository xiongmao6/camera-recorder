#pragma once

#include <QThread>
#include <QQueue>
#include <QMutex>
#include <QWaitCondition>
#include <QString>
#include <opencv2/opencv.hpp>

typedef struct _GstElement GstElement;

class VideoWriterThread : public QThread {
    Q_OBJECT
public:
    VideoWriterThread(QObject* parent = nullptr);
    ~VideoWriterThread();

    bool openFile(const QString& filename, int width, int height, double fps);
    void pushFrame(const cv::Mat& frame);
    void stop();
    void setInputFormat(const QString& fmt) { inputFormat = fmt; }
    bool isFileOpened() const { return fileOpened; }
    int getWrittenFrames() const { return writtenFrames; }
    double getFps() const { return inputFps; }

protected:
    void run() override;

private:
    void closePipeline();

    QQueue<cv::Mat> frameQueue;
    QMutex mutex;
    QWaitCondition cond;
    bool running = true;
    bool fileOpened = false;

    GstElement* pipeline = nullptr;
    GstElement* appsrc = nullptr;

    int inputWidth = 0;
    int inputHeight = 0;
    double inputFps = 30.0;
    int writtenFrames = 0;  // 实际写入帧数（写线程自增，主线程只读）
    QString inputFormat = "NV12";  // 默认 NV12（与 capture 线程匹配）
    static constexpr int MAX_QUEUE = 30;
};
