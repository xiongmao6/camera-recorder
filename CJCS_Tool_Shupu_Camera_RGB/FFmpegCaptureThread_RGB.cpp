#include "FFmpegCaptureThread_RGB.h"
#include "VideoWriterThread.h"
#include <QDebug>
#include <QTimer>

#include <gst/gst.h>
#include <dlfcn.h>

// flipCode → GStreamer videoflip method 映射表
//   flipCode -1: 不变       → method=0 (identity)
//   flipCode  0: 垂直翻转    → method=5 (vertical-flip)
//   flipCode  1: 水平翻转    → method=4 (horizontal-flip)
// BGR Mat 转 NV12（OpenCV 无直接 BGR→NV12，通过 I420 中转）
static cv::Mat bgrToNv12(const cv::Mat& bgr, int width, int height) {
    cv::Mat i420;
    cv::cvtColor(bgr, i420, cv::COLOR_BGR2YUV_I420);
    cv::Mat nv12(height * 3 / 2, width, CV_8UC1);
    size_t ySize = static_cast<size_t>(width) * height;
    std::memcpy(nv12.data, i420.data, ySize);
    const uint8_t* uPtr = i420.data + ySize;
    const uint8_t* vPtr = i420.data + ySize + ySize / 4;
    uint8_t* uvOut = nv12.data + ySize;
    for (size_t i = 0; i < ySize / 4; i++) {
        *uvOut++ = *uPtr++;
        *uvOut++ = *vPtr++;
    }
    return nv12;
}

static inline int flipMethodForCode(int code) {
    switch (code) {
        case 0:  return 5;
        case 1:  return 4;
        default: return 0;
    }
}

FFmpegCaptureThread_RGB::FFmpegCaptureThread_RGB() {
    static bool gstInited = false;
    if (!gstInited) {
        gst_init(nullptr, nullptr);
        gstInited = true;
    }
}

FFmpegCaptureThread_RGB::~FFmpegCaptureThread_RGB() {
    stop();
    wait();
}

int FFmpegCaptureThread_RGB::getFrameWidth() { return width; }
int FFmpegCaptureThread_RGB::getFrameHeight() { return height; }

void FFmpegCaptureThread_RGB::stop() {
    QMutexLocker locker(&mutex);
    running = false;
}

void FFmpegCaptureThread_RGB::setDeviceName(const QString& _deviceName) {
    deviceName = _deviceName;
}

void FFmpegCaptureThread_RGB::setFlipCode(int _flipCode) {
    flipCode = _flipCode;
}

void FFmpegCaptureThread_RGB::setResolution(const QString& res) {
    resolution = res;
    qDebug() << "get main thread resolution:" << resolution;
    width = resolution.split("x")[0].toInt();
    height = resolution.split("x")[1].toInt();
}

void FFmpegCaptureThread_RGB::setWriterThread(std::shared_ptr<VideoWriterThread> wt) {
    writerThread = wt;
}

void FFmpegCaptureThread_RGB::setSaveState(bool saving) {
    saveState.storeRelease(saving ? 1 : 0);
}

void FFmpegCaptureThread_RGB::resetFrameCount() {
    frameCount = 0;
}

void FFmpegCaptureThread_RGB::run() {
    qDebug() << "[Capture] GStreamer thread started";
    running = true;
    frameCount = 0;

    // GStreamer 管道：v4l2src → mppjpegdec(VPU硬解) → videoflip → appsink
    // NV12 原生格式，避免 videoconvert BGR 转换的性能瓶颈
    int method = flipMethodForCode(flipCode);
    QString pipelineStr = QString(
        "v4l2src device=%1"
        " ! image/jpeg,width=%2,height=%3"
        " ! mppjpegdec"
        " ! videoflip name=flip method=%4"
        " ! appsink name=sink")
        .arg(deviceName)
        .arg(width)
        .arg(height)
        .arg(method);

    qDebug() << "[Capture] Pipeline:" << pipelineStr;

    GError* error = nullptr;
    GstElement* pipeline = gst_parse_launch(pipelineStr.toUtf8().constData(), &error);

    if (!pipeline || error) {
        qWarning() << "[Capture] Failed to create pipeline:"
                     << (error ? error->message : "unknown");
        if (error) g_error_free(error);

        // Fallback: OpenCV V4L2（纯软件）
        qDebug() << "[Capture] Falling back to software V4L2...";
        cv::VideoCapture cap(deviceName.toStdString(), cv::CAP_V4L2);
        if (!cap.isOpened()) {
            qDebug() << "[Capture] Fallback also failed.";
            return;
        }
        cap.set(cv::CAP_PROP_FRAME_WIDTH, width);
        cap.set(cv::CAP_PROP_FRAME_HEIGHT, height);

        cv::Mat frame;
        while (true) {
            { QMutexLocker locker(&mutex); if (!running) break; }
            if (cap.read(frame) && !frame.empty()) {
                if (flipCode == 0) cv::flip(frame, frame, 0);
                else if (flipCode == 1) cv::flip(frame, frame, 1);

                if (saveState.loadAcquire() && writerThread) {
                    // 软件回退路径：将 BGR 转换为 NV12 以保持写线程格式一致
                    writerThread->pushFrame(bgrToNv12(frame, width, height));
                    frameCount++;
                    if (frameCount >= targetFrames) {
                        frameCount = 0;
                        saveState.storeRelease(0);
                        QTimer::singleShot(0, this, [this]() { emit requestRollover(); });
                    }
                }

                if (!displayTimer.isValid() || displayTimer.elapsed() >= 83) {
                    displayTimer.start();
                    emit frameCaptured_rgb(frame);
                }
            } else {
                QThread::msleep(1);
            }
        }
        cap.release();
        qDebug() << "[Capture] Fallback thread stopped.";
        return;
    }

    // 获取 videoflip 元素和 appsink
    GstElement* flip = gst_bin_get_by_name(GST_BIN(pipeline), "flip");
    GstElement* sink = gst_bin_get_by_name(GST_BIN(pipeline), "sink");
    if (!flip || !sink) {
        qWarning() << "[Capture] Failed to get pipeline elements";
        if (flip) gst_object_unref(flip);
        if (sink) gst_object_unref(sink);
        gst_object_unref(pipeline);
        return;
    }
    g_object_set(sink, "max-buffers", 1, "drop", TRUE, "sync", FALSE, NULL);
    gst_object_unref(sink);

    if (gst_element_set_state(pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        qWarning() << "[Capture] Failed to start pipeline";
        gst_object_unref(flip);
        gst_object_unref(pipeline);
        return;
    }
    qDebug() << "[Capture] GStreamer VPU decode started, flipMethod=" << method;

    int lastFlipMethod = method;
    bool fpsDetected = false;

    // 用 dlsym 直接获取 gst_app_sink_pull_sample，绕过 GObject 信号返回值封送问题
    typedef GstSample* (*PullSampleFn)(void*);
    static PullSampleFn pullSample = nullptr;
    if (!pullSample) {
        pullSample = (PullSampleFn)dlsym(RTLD_DEFAULT, "gst_app_sink_pull_sample");
        if (!pullSample) {
            qWarning() << "[Capture] gst_app_sink_pull_sample not found!";
            gst_object_unref(flip);
            gst_element_set_state(pipeline, GST_STATE_NULL);
            gst_object_unref(pipeline);
            return;
        }
    }

    // 帧率统计
    QElapsedTimer fpsTimer;
    fpsTimer.start();
    int fpsCount = 0;

    while (true) {
        { QMutexLocker locker(&mutex); if (!running) break; }

        // 每 30 帧输出一次实测帧率
        fpsCount++;
        if (fpsCount >= 30) {
            double ms = fpsTimer.elapsed();
            qDebug() << "[Capture] Real fps:" << (fpsCount * 1000.0 / ms) << "frameCount:" << frameCount;;
            fpsCount = 0;
            fpsTimer.start();
        }

        // 动态切换翻转方向（用户改变设置时）
        int newMethod = flipMethodForCode(flipCode);
        if (newMethod != lastFlipMethod) {
            g_object_set(flip, "method", newMethod, NULL);
            lastFlipMethod = newMethod;
            qDebug() << "[Capture] flip changed to method=" << newMethod;
        }

        // 直接调用 gst_app_sink_pull_sample，不经过 GObject 信号系统
        GstSample* sample = pullSample(sink);
        if (!sample) { QThread::msleep(1); continue; }

        // 从第一帧的 caps 中检测实际帧率
        if (!fpsDetected) {
            GstCaps* caps = gst_sample_get_caps(sample);
            if (caps && gst_caps_get_size(caps) > 0) {
                const GstStructure* s = gst_caps_get_structure(caps, 0);
                int fpsNum = 0, fpsDen = 1;
                if (gst_structure_get_fraction(s, "framerate", &fpsNum, &fpsDen) && fpsNum > 0 && fpsDen > 0) {
                    actualFps = fpsNum / fpsDen;
                    targetFrames = actualFps * 300;  // 5 分钟
                    qDebug() << "[Capture] Detected framerate:" << actualFps << "fps, targetFrames=" << targetFrames;
                } else {
                    // 若 caps 中没有 framerate，用工具函数取默认
                    actualFps = 30;
                }
            }
            fpsDetected = true;
        }

        GstBuffer* buffer = gst_sample_get_buffer(sample);

        // 直接映射 GstBuffer 数据为 cv::Mat，避免 memcpy
        GstMapInfo map;
        if (gst_buffer_map(buffer, &map, GST_MAP_READ)) {
            // 录制：推给写线程（NV12 格式，避免 videoconvert BGR 的性能瓶颈）
            if (saveState.loadAcquire() && writerThread) {
                cv::Mat frame(height * 3 / 2, width, CV_8UC1, map.data);
                writerThread->pushFrame(frame);
                frameCount++;
                if (frameCount >= targetFrames) {
                    frameCount = 0;
                    saveState.storeRelease(0);
                    QTimer::singleShot(0, this, [this]() { emit requestRollover(); });
                }
            }

            // 显示：降频发射信号，NV12→BGR 转换后发射（cv::Mat 深层拷贝以绕过 GstBuffer 生命周期）
            if (!displayTimer.isValid() || displayTimer.elapsed() >= 83) {
                displayTimer.start();
                cv::Mat nv12(height * 3 / 2, width, CV_8UC1, map.data);
                cv::Mat bgrFrame(height, width, CV_8UC3);
                cv::cvtColor(nv12, bgrFrame, cv::COLOR_YUV2BGR_NV12);
                emit frameCaptured_rgb(bgrFrame);
            }

            gst_buffer_unmap(buffer, &map);
        }
        gst_sample_unref(sample);
    }

    gst_object_unref(flip);
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(pipeline);
    qDebug() << "[Capture] Thread stopped.";
}
