# CJCS_Tool_Shupu_Camera_RGB 项目结构

## 项目概述

RK3576 平台上的摄像头录制工具，使用 GStreamer VPU（mppjpegdec/mpph264enc）进行硬件加速的视频采集和编码，支持 1920×1080 @ 30fps H.264 录制、自动分段保存（每 5 分钟切文件）、画面翻转。

## 目录结构

```
Shupu_CJCS/                          # 项目根目录
├── CJCS_Tool_Shupu_Camera_RGB/      # ← 本工程源码目录（核心）
│   ├── .pro 文件
│   │   ├── CJCS_Tool_Shupu_Camera_RGB.pro           # qmake 工程配置
│   │   ├── CJCS_Tool_Shupu_Camera_RGB.pro.user      # IDE 用户配置
│   │   ├── CJCS_Tool_Shupu_Camera_RGB.pro.user.153c561
│   │   └── CJCS_Tool_Shupu_Camera_RGB.pro.user.b8d7158
│   │
│   ├── 源文件
│   │   ├── main.cpp                                  # 入口，启动 QApplication
│   │   ├── cjcs_tool_shupu_camera_rgb.cpp            # 主窗口逻辑（UI 控制、录制管理）
│   │   ├── FFmpegCaptureThread_RGB.cpp               # 采集线程（GStreamer 拉流）
│   │   └── VideoWriterThread.cpp                     # 写入线程（GStreamer 编码 + 写文件）
│   │
│   ├── 头文件
│   │   ├── cjcs_tool_shupu_camera_rgb.h              # 主窗口类声明
│   │   ├── FFmpegCaptureThread_RGB.h                 # 采集线程类声明
│   │   └── VideoWriterThread.h                       # 写入线程类声明
│   │
│   ├── UI 文件
│   │   └── cjcs_tool_shupu_camera_rgb.ui             # Qt Designer 界面布局
│   │
│   └── 文档
│       └── PERF_DIAGNOSE.md                          # 性能诊断与优化记录
│
├── build-CJCS_Tool_Shupu_Camera_RGB-unknown-Release-dhf/  # 编译输出目录
│   ├── Makefile                    # 由 qmake 生成的构建文件
│   ├── .qmake.stash                # qmake 状态缓存
│   ├── ui_cjcs_tool_shupu_camera_rgb.h  # .ui → .h 自动生成
│   ├── CJCS_Tool_Shupu_Camera_RGB  # 可执行文件
│   ├── moc_predefs.h
│   ├── moc_*.cpp / moC_*.o         # Qt MOC 生成文件 + 编译产物
│   ├── *.o                         # 各 .cpp 编译目标文件
│   └── .claude/
│       └── settings.local.json     # Claude Code 本地配置
│
├── CJCS_Shupu_AiSOP_v2/           # 关联工程：AI SOP 分析（调用摄像头）
│   ├── C_Camera.cpp/h              # 摄像头模块（调用本工程功能）
│   ├── cjcs_shupu_aisop.cpp/h      # AI SOP 主逻辑
│   └── cjcs_shupu_aisop.ui
│
├── lib_CJCS_AiSOP/                 # 关联工程：AI SOP 算法库
│   ├── lib_cjcs_aisop.cpp/h
│   └── lib_CJCS_AiSOP.pro
│
├── build-CJCS_Shupu_AiSOP_v2-unknown-Release/    # AiSOP 编译输出
├── build-lib_CJCS_AiSOP-unknown-Release/          # 算法库编译输出
│
├── model/                          # AI 模型文件
├── TestData/                       # 测试数据
└── *.mp4                           # 测试视频文件
```

## 源码文件功能说明

### 核心文件

| 文件 | 类型 | 功能 |
|------|------|------|
| `main.cpp` | 入口 | 创建 QApplication，启动主窗口 |
| `cjcs_tool_shupu_camera_rgb.cpp` | UI 逻辑 | 主窗口事件处理：开/关相机、开始/停止录制、自动切文件(rollover)、分辨率/翻转选择、画面显示 |
| `FFmpegCaptureThread_RGB.cpp` | 采集线程 | GStreamer `v4l2src → mppjpegdec → videoflip → appsink` 硬解流水线，NV12 帧推送，帧率检测，回退 OpenCV V4L2 软件模式 |
| `VideoWriterThread.cpp` | 写入线程 | GStreamer `appsrc → videoconvert → mpph264enc → mp4mux → filesink` 硬编码流水线，阻塞队列背压，帧率统计 |

### 主类关系

```
CJCS_Tool_Shupu_Camera_RGB (QMainWindow)
├── owns → FFmpegCaptureThread_RGB (采集线程)
│            ├── emits → frameCaptured_rgb(cv::Mat)  → 主窗口 updateFrame_rgb()
│            └── emits → requestRollover()            → 主窗口 rolloverSave()
│
└── owns → VideoWriterThread (写入线程)
             ├── receives → pushFrame(cv::Mat)  ← 采集线程直接调用
             └── 通过 QThread 运行编码循环
```

### 数据流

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
videoflip   (VPU/GPU 翻转，无 CPU 开销)
  │
  ▼
appsink      (pull_sample)
  │
  ├── 录制路径 → VideoWriterThread::pushFrame(NV12)
  │                 │
  │                 ▼
  │              appsrc → videoconvert → I420 → mpph264enc → mp4mux → .mp4
  │
  └── 显示路径(83ms降频) → cvtColor(NV12→BGR) → emit → 主线程 QPixmap 显示
```

## .pro 工程配置解析

```
QT += core gui widgets concurrent multimedia     # Qt 模块
CONFIG += c++11 link_pkgconfig                    # C++11 + pkg-config
PKGCONFIG += gstreamer-1.0                        # GStreamer
# 请根据实际环境修改以下路径，或使用 pkg-config 自动检测
# INCLUDEPATH += $$PWD/third_party/SoModelLoader/    # SDK 头文件
# INCLUDEPATH += /usr/include/opencv4/              # OpenCV
# LIBS += $$PWD/third_party/SoModelLoader/libCJCS_Sdk_Common_QtFunction_rk3588_V3.1.1.so
# LIBS += /usr/lib/aarch64-linux-gnu/libopencv_*.so

# 使用 pkg-config 自动检测（推荐）
CONFIG += link_pkgconfig
PKGCONFIG += opencv4
```

## 外部依赖

| 依赖 | 用途 | 版本 |
|------|------|------|
| GStreamer | 多媒体流水线框架 | 1.22.9 |
| gstreamer1.0-rockchip1 | Rockchip MPP 插件(mppjpegdec/mpph264enc) | 1.14-4 |
| OpenCV | cv::Mat 容器、颜色转换 | 4.5.4 |
| Qt 5.15 | GUI、线程、信号槽 | 5.15.3 |
| CJCS SDK | 通用 Qt 功能库(rk3588) | V3.1.1 |

## 关键配置说明

- 分辨率：640×480 / 1280×720 / 1920×1080（默认 1920×1080）
- 帧率：自动检测相机帧率（通过 GstCaps framerate 协商）
- 分段时长：`targetFrames = actualFps × 300`（5 分钟）
- NV12 帧大小：`width × height × 3/2` 字节
- 显示降频：最大 12fps（83ms 间隔）
- 写线程队列：最大 30 帧（超过时背压阻塞）
