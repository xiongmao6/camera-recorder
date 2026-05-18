# Camera Recorder

RK3576 平台上的高性能摄像头录制工具，使用 Rockchip VPU 进行硬件加速，实现从 6fps 到 30fps 的性能提升。

## 项目简介

本项目是一个基于 Qt5 和 GStreamer 的摄像头录制应用程序，专为 RK3576/RK3588 平台优化。通过使用 Rockchip MPP VPU 进行硬件解码和编码，实现了 1920×1080 @ 30fps 的 H.264 视频录制。

### 核心优化

| 指标 | 优化前 (OpenCV) | 优化后 (VPU) | 提升 |
|------|----------------|-------------|------|
| 录制帧率 | ~5 fps | **~29 fps** | **5.8×** |
| 编码帧率 | ~5 fps | **~29 fps** | **5.8×** |
| CPU 占用 | 高 | 低 | 显著降低 |

## 技术栈

- **Qt 5.15**: GUI 框架、线程管理、信号槽机制
- **GStreamer 1.22**: 多媒体流水线框架
- **Rockchip MPP**: VPU 硬件编解码 (mppjpegdec/mpph264enc)
- **OpenCV 4.5**: 图像处理、格式转换
- **C++11**: 核心编程语言

## 功能特性

- ✅ **硬件加速**: 使用 RK VPU 进行 MJPEG 解码和 H.264 编码
- ✅ **高性能录制**: 1920×1080 @ 30fps 稳定录制
- ✅ **自动分段**: 每 5 分钟自动切分文件，避免单文件过大
- ✅ **画面翻转**: 支持水平和垂直翻转，VPU 原生处理无性能损失
- ✅ **实时预览**: 12fps 降频显示，降低 CPU 负担
- ✅ **多分辨率**: 支持 640×480 / 1280×720 / 1920×1080
- ✅ **回退机制**: VPU 失败时自动回退到 OpenCV V4L2 软件模式

## 系统要求

### 硬件
- Rockchip RK3576 或 RK3588 平台
- USB 摄像头 (支持 MJPEG 格式)

### 软件依赖
```bash
# GStreamer 及 Rockchip 插件
sudo apt install gstreamer1.0-tools gstreamer1.0-plugins-base \
    gstreamer1.0-plugins-good gstreamer1.0-plugins-bad \
    gstreamer1.0-rockchip1

# Qt5 开发库
sudo apt install qt5-default libqt5widgets5-dev

# OpenCV
sudo apt install libopencv-dev
```

## 构建说明

```bash
# 克隆仓库
git clone https://github.com/xiongmao6/camera-recorder.git
cd camera-recorder

# 使用 qmake 构建
qmake camera_recorder.pro
make -j$(nproc)

# 运行
./camera_recorder
```

## 项目结构

```
camera-recorder/
├── main.cpp                          # 程序入口
├── camera_recorder.cpp               # 主窗口逻辑
├── camera_recorder.h
├── camera_recorder.ui                # Qt Designer 界面
├── FFmpegCaptureThread_RGB.cpp       # 采集线程 (GStreamer VPU)
├── FFmpegCaptureThread_RGB.h
├── VideoWriterThread.cpp             # 写入线程 (VPU 编码)
├── VideoWriterThread.h
├── camera_recorder.pro               # qmake 工程文件
├── README.md                         # 本文件
├── STRUCTURE.md                      # 项目结构文档
└── PERF_DIAGNOSE.md                  # 性能优化记录
```

## 数据流架构

```
Camera (/dev/video25)
  │  MJPEG @ 1920×1080 30fps
  ▼
v4l2src
  │
  ▼
mppjpegdec  (VPU 硬解 → NV12)
  │
  ▼
videoflip   (VPU/GPU 翻转)
  │
  ▼
appsink
  │
  ├── 录制路径 → VideoWriterThread::pushFrame(NV12)
  │                 │
  │                 ▼
  │              appsrc → videoconvert → I420 → mpph264enc → mp4mux → .mp4
  │
  └── 显示路径(12fps降频) → cvtColor(NV12→BGR) → QPixmap 显示
```

## 关键技术点

### 1. NV12 全链路保持

优化前的瓶颈在于 `videoconvert` 将 NV12→BGR 的颜色空间转换完全在 CPU 上执行，1920×1080@30fps 的计算量过大。

**解决方案**: 采集、录制全链路保持 NV12 格式，仅在显示时做一次转换。

### 2. VPU 硬件编解码

- **解码**: `mppjpegdec` - Rockchip MPP JPEG 硬件解码器
- **编码**: `mpph264enc` - Rockchip MPP H.264 硬件编码器
- **格式转换**: `videoconvert` NV12→I420 (轻量级 UV 分平面)

### 3. 背压机制

写线程使用阻塞队列（最大 30 帧），队列满时采集线程阻塞等待，避免内存无限增长。

## 性能诊断

详细优化过程记录在 [PERF_DIAGNOSE.md](./PERF_DIAGNOSE.md)，包括：
- 瓶颈定位方法
- 各级 pipeline 基准测试
- 优化前后对比数据

## 许可证

MIT License

## 致谢

- Rockchip MPP 团队提供的硬件编解码支持
- GStreamer 社区的多媒体框架
