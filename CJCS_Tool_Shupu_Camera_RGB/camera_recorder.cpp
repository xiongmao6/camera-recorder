#include "camera_recorder.h"
#include "ui_camera_recorder.h"
#include <QButtonGroup>
#include <QPushButton>
#include <QCoreApplication>
#include <QElapsedTimer>

CameraRecorder::CameraRecorder(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::CameraRecorder)
{
    ui->setupUi(this);

    qRegisterMetaType<cv::Mat>("cv::Mat");

    //相机相关设置
    ui->comboBox_camlist->addItems(getCameraDevices());
    onCameraSettingChanged();
    connect(ui->comboBox_camlist, QOverload<int>::of(&QComboBox::currentIndexChanged),
        this, &CameraRecorder::onCameraSettingChanged);

    //按钮槽函数
    connect(ui->pushButto_opencam, &QPushButton::clicked,
        this, &CameraRecorder::on_pushButton_openCam_clicked);
    connect(ui->pushButton, &QPushButton::clicked,
        this, &CameraRecorder::on_pushButton_save_clicked);

    connect(ui->comboBox_imgflip, QOverload<int>::of(&QComboBox::currentIndexChanged),
        this, &CameraRecorder::onFlipSettingChanged);
    connect(ui->comboBox_resolution, QOverload<int>::of(&QComboBox::currentIndexChanged),
        this, &CameraRecorder::onResolutionSettingChanged);


    ui->pushButton->setStyleSheet("background-color: red; ");
    ui->pushButto_opencam->setStyleSheet("background-color: red; ");
}

CameraRecorder::~CameraRecorder()
{
    delete ui;
}

void CameraRecorder::on_pushButton_openCam_clicked()
{
    if (!camerasRunning) {
        startCameraThreads();
        ui->pushButto_opencam->setText(QStringLiteral("Close Cam"));
        ui->comboBox_resolution->setEnabled(false);
        ui->comboBox_camlist->setEnabled(false);
    }
    else {
        stopCameraThreads();
        ui->pushButto_opencam->setText(QStringLiteral("Open Cam"));
        ui->comboBox_resolution->setEnabled(true);
        ui->comboBox_camlist->setEnabled(true);
    }
}

void CameraRecorder::on_pushButton_save_clicked()
{
    if (!camerasRunning) {
        QMessageBox::warning(this, "Warning", "Open camera first!");
        return;
    }

    if (ui->pushButton->text() == "Recording...") {
        isSave = false;
        capThread_rgb->setSaveState(false);
        capThread_rgb->setWriterThread(nullptr);

        if (writerThread) {
            writerThread->stop();
            writerThread->wait();
            writerThread.reset();
        }

        ui->pushButton->setText("Start Save");
        ui->pushButton->setStyleSheet("background-color: red;");
        ui->lineEdit_savenum->setText("0 s");
        if (countdownTimer) countdownTimer->stop();
        return;
    }

    QString basePath = ui->lineEdit->text().trimmed();
    if (basePath.isEmpty()) {
        QMessageBox::warning(this, "Warning", "Save path is None!");
        return;
    }

    savePath = ui->lineEdit->text();
    savePath.replace("\\", "/");

    // 当前选择
    savePath_ = savePath + "/";

    CreateFolder(savePath_);

    QString filename = QDateTime::currentDateTime().toString("yyyy_MM_dd_HH_mm_ss_zzz") + ".mp4";
    currentVideoPath = savePath_ + filename;

    int width = capThread_rgb->getFrameWidth();
    int height = capThread_rgb->getFrameHeight();
    writerThread = std::make_shared<VideoWriterThread>();
    if (!writerThread->openFile(currentVideoPath, width, height, capThread_rgb->getActualFps())) {
        QMessageBox::warning(this, "Error", "Failed to open video writer with VPU encoder.");
        writerThread.reset();
        return;
    }
    writerThread->start();

    // 采集线程直接推帧给写线程，不经过主线程
    capThread_rgb->setWriterThread(writerThread);
    capThread_rgb->setSaveState(true);

    ui->pushButton->setText("Recording...");
    ui->pushButton->setStyleSheet("background-color: green;");
    isSave = true;

    recordSeconds = 0;
    ui->lineEdit_savenum->setText(QString("%1 s").arg(recordSeconds));

    if (!countdownTimer) {
        countdownTimer = new QTimer(this);
        connect(countdownTimer, &QTimer::timeout, this, [this]() {
            // 按实际写入帧数显示时长，保证 UI 与视频完全一致
            int sec = (writerThread && writerThread->isRunning())
                      ? writerThread->getWrittenFrames() / static_cast<int>(writerThread->getFps())
                      : 0;
            ui->lineEdit_savenum->setText(QString("%1 s").arg(sec));
        });
    }
    countdownTimer->start(1000);
}

void CameraRecorder::onCameraSettingChanged()
{
    ui->comboBox_resolution->clear();

    // Linux + FFmpeg：不使用 QCamera
    QStringList resolutions;
    resolutions << "640x480"
                << "1280x720"
                << "1920x1080";

    ui->comboBox_resolution->addItems(resolutions);

    if (resolutions.contains("1920x1080"))
        ui->comboBox_resolution->setCurrentText("1920x1080");
}

void CameraRecorder::updateFrame_rgb(cv::Mat frame)
{
    // 此函数仅负责界面显示，录制帧由采集线程直接推给写线程
    if (!camerasRunning) return;

    QSize labelSize = ui->label_show->size();
    if (labelSize.width() > 0 && labelSize.height() > 0) {
        cv::Mat small;
        cv::resize(frame, small, cv::Size(labelSize.width(), labelSize.height()),
                   0, 0, cv::INTER_NEAREST);
        QPixmap pix = QPixmap::fromImage(Mat2QImage(small));
        ui->label_show->setAlignment(Qt::AlignCenter);
        ui->label_show->setPixmap(pix);
    }
}

void CameraRecorder::onFlipSettingChanged()
{
    int flipCode = ui->comboBox_imgflip->currentIndex() - 1;
    if (capThread_rgb)
        capThread_rgb->setFlipCode(flipCode);
}

void CameraRecorder::onResolutionSettingChanged()
{
    QString ui_resolution = ui->comboBox_resolution->currentText();
    if (capThread_rgb)
        capThread_rgb->setResolution(ui_resolution);

}

QImage CameraRecorder::Mat2QImage(cv::Mat& image)
{
    QImage img;
    if (image.channels() == 3) {
        // Qt 5.14+ 支持 Format_BGR888，直接包装 BGR 数据省掉 cvtColor
        img = QImage(image.data, image.cols, image.rows, image.step, QImage::Format_BGR888);
    }
    else if (image.channels() == 1) {
        img = QImage(image.data, image.cols, image.rows, image.step, QImage::Format_Grayscale8);
    }
    return img;
}

QStringList CameraRecorder::getCameraDevices()
{
    QProcess process;
    QStringList devices;

    process.start("v4l2-ctl", { "--list-devices" });
    process.waitForFinished();

    QString output = process.readAllStandardOutput();

    QRegularExpression re("/dev/video\\d+");
    auto it = re.globalMatch(output);
    while (it.hasNext()) {
        devices << it.next().captured(0);
    }

    devices.removeDuplicates();
    return devices;
}

void CameraRecorder::rolloverSave()
{
    // 停止当前写入
    if (writerThread) {
        writerThread->stop();
        writerThread->wait();
        writerThread.reset();
    }

    // 丢弃事件循环中堆积的旧帧
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);

    capThread_rgb->setWriterThread(nullptr);

    if (ui->checkBox_isAutoSave->isChecked()) {
        // 直接开启下一段录制，不走 on_pushButton_save_clicked()
        // （按钮文字为 "Recording..."，走按钮会误判为"停止"）
        QString filename = QDateTime::currentDateTime().toString("yyyy_MM_dd_HH_mm_ss_zzz") + ".mp4";
        currentVideoPath = savePath_ + filename;

        int width = capThread_rgb->getFrameWidth();
        int height = capThread_rgb->getFrameHeight();
        writerThread = std::make_shared<VideoWriterThread>();
        if (!writerThread->openFile(currentVideoPath, width, height, capThread_rgb->getActualFps())) {
            qWarning() << "[Rollover] Failed to create writer, stopping auto-save";
            writerThread.reset();
            ui->pushButton->setText("Start Save");
            ui->pushButton->setStyleSheet("background-color: red;");
            ui->lineEdit_savenum->setText("0 s");
            if (countdownTimer) countdownTimer->stop();
            return;
        }
        writerThread->start();
        capThread_rgb->setWriterThread(writerThread);
        capThread_rgb->setSaveState(true);
    } else {
        ui->pushButton->setText("Start Save");
        ui->pushButton->setStyleSheet("background-color: red;");
        ui->lineEdit_savenum->setText("0 s");
        if (countdownTimer) countdownTimer->stop();
    }
}

void CameraRecorder::showStatusMessage(const QString &msg)
{
    ui->statusbar->showMessage(msg, 3000);
}

void CameraRecorder::startCameraThreads()
{
    if (camerasRunning) return;

    try {
        QString camName = ui->comboBox_camlist->currentText();
        int flipCode = ui->comboBox_imgflip->currentIndex() - 1;

        if (!capThread_rgb) {
            capThread_rgb = new FFmpegCaptureThread_RGB();

            connect(capThread_rgb, &FFmpegCaptureThread_RGB::frameCaptured_rgb,
                this, &CameraRecorder::updateFrame_rgb,
                Qt::QueuedConnection);

            // 采集线程帧数写满后通知主线程切文件
            connect(capThread_rgb, &FFmpegCaptureThread_RGB::requestRollover,
                this, &CameraRecorder::rolloverSave,
                Qt::QueuedConnection);
        }

        onResolutionSettingChanged();
        capThread_rgb->setDeviceName(camName);
        capThread_rgb->setFlipCode(flipCode);
        capThread_rgb->start();

        camerasRunning = true;
        showStatusMessage(QStringLiteral("相机采集中..."));
        ui->pushButto_opencam->setStyleSheet("background-color: green;");
    }
    catch (...) {
        QMessageBox::warning(this, QStringLiteral("错误"), QStringLiteral("启动相机失败！"));
        stopCameraThreads();
    }
}

void CameraRecorder::stopCameraThreads()
{
    if (capThread_rgb && camerasRunning) {
        capThread_rgb->setSaveState(false);
        capThread_rgb->setWriterThread(nullptr);
        capThread_rgb->stop();
        capThread_rgb->wait();
        delete capThread_rgb;
        capThread_rgb = nullptr;
    }

    if (writerThread) {
        writerThread->stop();
        writerThread->wait();
        writerThread.reset();
    }

    ui->pushButto_opencam->setStyleSheet("background-color: red;");
    camerasRunning = false;
    showStatusMessage(QStringLiteral("相机已停止"));
    QThread::msleep(300);
}
