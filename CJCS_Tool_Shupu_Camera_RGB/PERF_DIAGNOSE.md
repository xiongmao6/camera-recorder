# CJCS_Tool_Shupu_Camera_RGB 性能诊断与优化记录

## 问题现象

录制时 CPU 占用率高，录制帧率仅约 **5fps**，导致：
- 视频时长远小于实际录制时长（录制 10 秒 → 视频仅约 1.8 秒）
- 视频播放为倍速/跳帧效果（把过少帧按 30fps 压制）

## 诊断过程

### 逐级基准测试

编写 `pipeline_bench.cpp` 对各 GStreamer pipeline 阶段独立测速（10 秒持续拉流）：

| # | Pipeline 配置 | 帧率 | 说明 |
|---|---------------|------|------|
| 1 | v4l2src → appsink（原始 MJPEG 读取） | **29.8 fps** | 相机本身正常 |
| 2 | + mppjpegdec（VPU 硬解 → NV12） | **29.8 fps** | VPU 解码正常 |
| 3 | + videoconvert → **BGR** | **5.8 fps** | ❌ **瓶颈** |
| 4 | + full (BGR + videoflip) | 5.3 fps | ❌ |
| 5 | NV12 + videoflip（**避开 BGR**） | **29.8 fps** | ✅ videoflip 无开销 |
| 6 | videoconvert → I420 | 8.9 fps | ❌ 也慢 |
| 7 | v4l2convert → BGR（RGA 硬件） | FAILED | 驱动未安装 |

### 结论

**`videoconvert` 将 NV12→BGR 颜色空间转换是 CPU 瓶颈。**

mppjpegdec VPU 硬解输出原生 NV12（YUV 4:2:0 semi-planar），但原先流程强制通过 `videoconvert` 转为 BGR（`video/x-raw,format=BGR`），这一转换完全在 ARM CPU（Cortex-A76/A55）上执行，1920×1080@30fps 的 NV12→BGR 计算量过大，导致流水线仅跑出 **~6fps**。

## 修改方案

**全链路保持 NV12 格式，避免颜色空间转换。**

### 1. Capture 流水线移除 BGR 转换

文件：`FFmpegCaptureThread_RGB.cpp`

**修改前：**
```
v4l2src ... ! mppjpegdec ! videoconvert ! video/x-raw,format=BGR ! videoflip ! appsink
```

**修改后：**
```
v4l2src ... ! mppjpegdec ! videoflip ! appsink
```

mppjpegdec 直接输出 NV12，videoflip 支持 NV12 原生格式，无需任何转换。

### 2. 录制路径直接推送 NV12

```cpp
// Before (BGR):
cv::Mat frame(height, width, CV_8UC3, map.data);
writerThread->pushFrame(frame);

// After (NV12):
cv::Mat frame(height * 3 / 2, width, CV_8UC1, map.data);
writerThread->pushFrame(frame);
```

NV12 帧大小 = `width × height × 3/2`，用一个 `CV_8UC1` Mat 包装。

### 3. 显示路径（12fps 降频）

仅在显示帧时（~83ms 间隔）做一次 NV12→BGR 转换：

```cpp
cv::Mat nv12(height * 3 / 2, width, CV_8UC1, map.data);
cv::Mat bgrFrame(height, width, CV_8UC3);
cv::cvtColor(nv12, bgrFrame, cv::COLOR_YUV2BGR_NV12);
emit frameCaptured_rgb(bgrFrame);
```

由于 OpenCV 4.5.4 无 `COLOR_BGR2YUV_NV12` 反向转换，回退路径（OpenCV V4L2 软件模式）通过 `COLOR_BGR2YUV_I420` + UV 交错转换实现 BGR→NV12。

### 4. 写线程默认格式改为 NV12

文件：`VideoWriterThread.h` / `VideoWriterThread.cpp`

- 新增 `setInputFormat()` 方法
- 默认 `inputFormat` 从 `"BGR"` 改为 `"NV12"`
- appsrc caps 从硬编码 `"BGR"` 改为使用 `inputFormat` 变量

写线程 pipeline 中原有的 `videoconvert ! video/x-raw,format=I420` 负责 NV12→I420 转换，这是 YUV 4:2:0 semi-planar → YUV 4:2:0 planar 的轻量级转换（仅 UV 分平面），由 GStreamer NEON 优化，开销极低。

### 5. 自动保存换段逻辑修复

文件：`cjcs_tool_shupu_camera_rgb.cpp`

**问题：** `rolloverSave()` 调用 `on_pushButton_save_clicked()` 开启下一段录制，但该函数入口通过按钮文字判断"开始"还是"停止"录制。自动保存换段时按钮文字为 `"Recording..."`，导致被误判为"停止"，直接 return，不会开启下一段。

**修复：** `rolloverSave()` 不再经过按钮槽函数，检测到 `checkBox_isAutoSave` 勾选时直接创建新 writer 并启动下一段录制。

## 测试结果

| 指标 | 修改前 | 修改后 | 提升 |
|------|--------|--------|------|
| Capture 帧率 | ~5 fps | **~29 fps** | **5.8×** |
| Encode 帧率 | ~5 fps | **~29 fps** | **5.8×** |
| 丢帧率 | 0% | 0% | — |
| 视频时长(10s 录制) | 1.8s | **9.6s** | ✅ 正确 |

录制的 H.264 文件：1920×1080 @ 30fps，时长与实际录制一致，无跳帧。

## 相关文件

- `FFmpegCaptureThread_RGB.cpp` — Capture 流水线 NV12 化
- `FFmpegCaptureThread_RGB.h` — 无需修改
- `VideoWriterThread.h` — 新增 `setInputFormat()` + 默认 NV12
- `VideoWriterThread.cpp` — appsrc caps 动态格式
