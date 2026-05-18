#include "VideoWriterThread.h"
#include <QDebug>

#include <gst/gst.h>

VideoWriterThread::VideoWriterThread(QObject* parent)
    : QThread(parent) {}

VideoWriterThread::~VideoWriterThread() {
    stop();
    wait();
}

bool VideoWriterThread::openFile(const QString& filename, int width, int height, double fps) {
    closePipeline();

    static bool gstInited = false;
    if (!gstInited) {
        gst_init(nullptr, nullptr);
        gstInited = true;
    }

    inputWidth = width;
    inputHeight = height;
    inputFps = fps;

    // GStreamer pipeline: appsrc → videoconvert → I420 → mpph264enc (VPU) → ...
    // block=true + max-bytes=30000000: 允许 ~10 帧流水线，不串行等待
    QString pipelineStr = QString(
        "appsrc name=src block=true max-bytes=30000000 format=3 "
        "! videoconvert ! video/x-raw,format=I420 "
        "! mpph264enc ! h264parse config-interval=-1 "
        "! mp4mux ! filesink location=\"%1\"")
        .arg(filename);

    qDebug() << "[VideoWriter] Pipeline:" << pipelineStr;

    GError* error = nullptr;
    pipeline = gst_parse_launch(pipelineStr.toUtf8().constData(), &error);

    if (!pipeline || error) {
        qWarning() << "[VideoWriter] Failed to create pipeline:"
                     << (error ? error->message : "unknown");
        if (error) g_error_free(error);
        return false;
    }

    appsrc = GST_ELEMENT(gst_bin_get_by_name(GST_BIN(pipeline), "src"));
    if (!appsrc) {
        qWarning() << "[VideoWriter] Failed to get appsrc";
        gst_object_unref(pipeline);
        pipeline = nullptr;
        return false;
    }

    // 程序化设置 appsrc caps，避免 GStreamer pipeline 字符串引号解析问题
    GstCaps* caps = gst_caps_new_simple("video/x-raw",
        "format", G_TYPE_STRING, inputFormat.toUtf8().constData(),
        "width", G_TYPE_INT, width,
        "height", G_TYPE_INT, height,
        "framerate", GST_TYPE_FRACTION, static_cast<int>(fps + 0.5), 1, nullptr);
    g_object_set(appsrc, "caps", caps, nullptr);
    gst_caps_unref(caps);

    // 启动管道
    if (gst_element_set_state(pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        qWarning() << "[VideoWriter] Failed to start pipeline";
        gst_object_unref(appsrc);
        appsrc = nullptr;
        gst_object_unref(pipeline);
        pipeline = nullptr;
        return false;
    }

    fileOpened = true;
    qDebug() << "[VideoWriter] VPU encoding started";
    return true;
}

void VideoWriterThread::pushFrame(const cv::Mat& frame) {
    QMutexLocker locker(&mutex);
    if (!running || !fileOpened) return;

    // 队列满时阻塞等写线程消费，提供背压
    while (running && frameQueue.size() >= MAX_QUEUE) {
        cond.wait(&mutex);
    }
    if (!running) return;

    frameQueue.enqueue(frame.clone());
    cond.wakeOne();
}

void VideoWriterThread::stop() {
    QMutexLocker locker(&mutex);
    running = false;
    cond.wakeAll();
}

void VideoWriterThread::run() {
    int64_t frameNum = 0;
    QElapsedTimer fpsTimer;
    fpsTimer.start();
    int fpsCount = 0;

    while (true) {
        cv::Mat frame;
        {
            QMutexLocker locker(&mutex);
            if (!running && frameQueue.isEmpty()) break;

            if (frameQueue.isEmpty()) {
                cond.wait(&mutex);
                continue;
            }
            frame = frameQueue.dequeue();
            cond.wakeOne();  // 唤醒可能阻塞的 pushFrame
        }

        if (!fileOpened || !appsrc || !pipeline) continue;

        // 创建 GstBuffer，拷贝帧数据
        const size_t size = static_cast<size_t>(frame.total()) * frame.elemSize();
        GstBuffer* buffer = gst_buffer_new_allocate(nullptr, size, nullptr);

        GstMapInfo map;
        if (gst_buffer_map(buffer, &map, GST_MAP_WRITE)) {
            std::memcpy(map.data, frame.data, size);
            gst_buffer_unmap(buffer, &map);
        }

        // 设置 PTS（block=true 时以实际推送时间为准，但给个合理值）
        GST_BUFFER_PTS(buffer) = gst_util_uint64_scale(
            static_cast<guint64>(frameNum), GST_SECOND,
            static_cast<guint>(inputFps));
        GST_BUFFER_DURATION(buffer) = gst_util_uint64_scale(
            1, GST_SECOND, static_cast<guint>(inputFps));
        GST_BUFFER_OFFSET(buffer) = frameNum;
        frameNum++;

        // 推给 appsrc（block=true 时若管道忙会阻塞）
        GstFlowReturn flowRet = GST_FLOW_ERROR;
        g_signal_emit_by_name(appsrc, "push-buffer", buffer, &flowRet);
        gst_buffer_unref(buffer);

        if (flowRet != GST_FLOW_OK) {
            qWarning() << "[VideoWriter] Push failed:" << flowRet;
            break;
        }
        writtenFrames++;  // 实际推入编码管道的帧数

        // 每 30 帧输出一次编码实测帧率
        fpsCount++;
        if (fpsCount >= 30) {
            double ms = fpsTimer.elapsed();
            qDebug() << "[Writer] Encode fps:" << (fpsCount * 1000.0 / ms)
                     << "queue:" << frameQueue.size();
            fpsCount = 0;
            fpsTimer.start();
        }
    }

    // 发送 EOS
    if (appsrc) {
        g_signal_emit_by_name(appsrc, "end-of-stream");
    }

    // 等待 EOS
    if (pipeline) {
        GstBus* bus = gst_element_get_bus(pipeline);
        if (bus) {
            gst_bus_timed_pop_filtered(bus, GST_CLOCK_TIME_NONE,
                static_cast<GstMessageType>(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
            gst_object_unref(bus);
        }
    }

    closePipeline();
    qDebug() << "[VideoWriter] Encoding finished.";
}

void VideoWriterThread::closePipeline() {
    if (pipeline) {
        gst_element_set_state(pipeline, GST_STATE_NULL);
        gst_object_unref(pipeline);
        pipeline = nullptr;
    }
    // appsrc 被 pipeline 持有，pipeline ref 减 0 时自动释放
    appsrc = nullptr;
    fileOpened = false;
}
