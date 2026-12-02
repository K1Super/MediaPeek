<p align="center">
  <img src="src/app/assets/logo.png" width="120" height="120" alt="MediaPeek">
</p>

<h1 align="center">MediaPeek</h1>

<p align="center">轻快、纯粹的 Windows 图片与视频查看器</p>

MediaPeek 以原生 Windows 窗口与硬件加速渲染为核心，专注大图与视频的顺滑浏览。没有多余面板与臃肿功能，打开即可查看，滚轮即可切换。

## 特性

- 硬件加速：Direct3D 11 与 Direct2D 渲染，缩放、拖动与切换实时流畅
- 图片与视频统一浏览：同一目录下按顺序连续查看
- 顺手交互：滚轮切换媒体，Ctrl + 滚轮缩放图片或调节视频音量
- 完整查看能力：适应窗口与原始尺寸、无级缩放、平移、顺时针旋转、全屏
- 照片编辑：JPEG、PNG、BMP、TIFF 支持 90° 旋转、水平/垂直翻转、自由角度旋转与自由裁剪，可直接覆盖保存或另存为；其他格式仅保留查看与删除
- 视频编辑：右侧工具条「编辑」进入统一编辑会话，底栏在「画面」与「时长」之间切换，可覆盖原文件或另存为新的 MP4；重新编码前会明确提示画质影响
- 视频播放：基于 libmpv，支持播放暂停、进度拖动、音量与静音，0.5× 至 2× 倍速切换
- 文件操作：右键菜单支持复制文件、复制文件路径、用系统默认应用打开、在资源管理器中定位、查看文件属性与删除
- 安全删除：Delete 移至回收站；Shift + Delete 与右键菜单删除为永久删除，均需先确认
- 系统集成：单实例运行，仅注册右键「打开方式」，不接管默认应用与文件图标
- 当前用户安装：安装包无需管理员权限

## 支持格式

| 类型 | 格式 |
| --- | --- |
| 图片 | JPEG、PNG、GIF、WebP、BMP、TIFF、ICO、AVIF、HEIC / HEIF |
| 视频 | MP4、MOV、MKV、WebM、AVI、WMV、FLV、TS、M2TS、MPG / MPEG |

AVIF、HEIC / HEIF 依赖系统已安装的 WIC 解码器；GIF 显示首帧。

## 快捷键

| 操作 | 快捷键 |
| --- | --- |
| 上一项 / 下一项 | 滚轮、Page Up / Page Down；方向键（图片模式） |
| 缩放图片 | Ctrl + 滚轮、+ / - |
| 适应窗口 / 原始尺寸 | 0 / 1，或双击图片 |
| 平移图片 | 按住左键拖动 |
| 旋转图片 | R |
| 照片编辑 | 图片右侧浮动工具条 |
| 裁剪应用 / 取消 | Enter / Esc |
| 视频编辑 | 视频右侧浮动工具条「编辑」，底栏切换「画面」与「时长」 |
| 视频重置编辑 | 视频右侧浮动工具条「重置」 |
| 视频裁剪微调 | 方向键；Shift + 方向键加速 |
| 截取滑柄微调 | 方向键；Shift + 方向键移动 1 秒 |
| 打开文件 | Ctrl + O |
| 全屏 | F11、Alt + Enter，或双击视频画面 |
| 退出全屏 / 关闭 | Esc |
| 播放 / 暂停 | 空格 |
| 快退 / 快进 5 秒 | ← / →（视频模式） |
| 音量 / 静音 | ↑ / ↓、M（视频模式） |
| 播放倍速 | 视频底栏倍速芯片 |
| 文件菜单 | 右键 |
| 文件属性 | 右键菜单 → 文件属性 |
| 删除到回收站 | Delete |
| 永久删除 | Shift + Delete |

## 系统要求

- Windows 10 / Windows 11（64 位）
- 支持 Direct3D 11 的显卡
- 视频播放依赖随应用分发的 libmpv
- 视频导出依赖系统自带的 Media Foundation H.264 编码器（Windows 10 / 11 默认提供）

## 安装

运行 `MediaPeekSetup.exe`，按当前用户安装到本地应用目录，无需管理员权限。卸载时会在系统设置中移除程序、快捷方式与相关注册表项。

## 从源码构建

需要 Visual Studio 2026（MSVC x64）与 CMake 3.25 或更高版本。仓库通过 Git LFS 管理 libmpv 与 FFmpeg 动态库，克隆前请确认已安装 Git LFS。

```powershell
git lfs install
git clone https://github.com/K1Super/MediaPeek.git
cd MediaPeek
cmake --preset msvc-x64
cmake --build --preset release
```

运行测试：

```powershell
ctest --preset release
```

生成安装包（需要 NSIS 3.11）：

```powershell
powershell -ExecutionPolicy Bypass -File installer/build_installer.ps1
```

## 第三方组件

视频播放使用 [libmpv](https://github.com/mpv-player/mpv)，以 LGPL-2.1-or-later 授权，动态加载并随应用分发。许可证全文、构建来源与校验信息见 [third_party/mpv](third_party/mpv)。

视频导出使用 [FFmpeg](https://ffmpeg.org/) 9.1 的最小 LGPL 共享构建，动态加载并随应用分发；zlib 以静态方式链接，libwinpthread 随包提供。许可证、声明与精确哈希见 [third_party/ffmpeg](third_party/ffmpeg)。

JPEG 编辑与无损旋转使用 [libjpeg-turbo](https://github.com/libjpeg-turbo/libjpeg-turbo)，以 IJG/BSD 授权静态链接，许可证见 `third_party/jpeg-turbo/LICENSE.md`。

## 许可证

MediaPeek 以 [MIT](LICENSE) 许可证免费开源，可自由使用、修改与分发。
