# 第三方组件与许可证

## 目录

- [1. 组件清单](#1-组件清单)
- [2. 获取方式与仓库边界](#2-获取方式与仓库边界)
- [3. 系统组件](#3-系统组件)

## 1. 组件清单

| 组件 | 版本 | 许可证 | 用途 | 获取方式 |
|---|---|---|---|---|
| Dear ImGui | v1.91.8 | MIT | UI 绘制、DX11 与 Win32 后端 | 构建时 FetchContent 拉取，编译进静态库 |
| Catch2 | v3.5.4 | BSL-1.0（Boost Software License 1.0） | 单元测试框架 | 构建时 FetchContent 拉取；仅测试目标链接 |
| md4c | master | MIT | Markdown 解析（`QPK_ENABLE_MARKDOWN`，默认 ON） | 构建时 FetchContent 拉取，`md4c.c` 编译进静态库 |
| PDFium | 按需启用 | BSD-3-Clause | PDF 渲染（`QPK_ENABLE_PDFIUM`，默认 OFF，可选） | 预编译包下载解压；未启用时 PDF 走降级卡片 |
| libarchive | 按需启用 | BSD-2-Clause | 压缩包读取（`QPK_ENABLE_ARCHIVE`，默认 OFF，可选） | `find_package` 从系统 / vcpkg 前缀查找；未找到时降级 OFF |

## 2. 获取方式与仓库边界

- 源码类依赖（ImGui、md4c、Catch2）在构建阶段由 CMake `FetchContent` 拉取并编译，仓库本身不内置这些第三方源码或二进制。
- 可选二进制依赖（PDFium 预编译包、libarchive 开发包）只在对应开关打开时获取；获取失败或布局不完整时构建降级为关闭该组件，并给出告警，默认离线构建仍可成功。
- 下载与解压产物只落在构建目录（`build/`）下，不进入版本控制。
- 各组件的完整许可证文本以其源码包内的 LICENSE 文件为准；发布分发包时应随附对应许可证文本。

## 3. 系统组件

以下能力来自 Windows 系统 / Windows SDK，随操作系统分发，不作为第三方库打包：

| 系统能力 | 用途 |
|---|---|
| WIC（Windows Imaging Component） | 图片解码、EXIF 方向、像素格式转换 |
| DirectWrite | 字体加载、字形排版与样张渲染 |
| Media Foundation | 视频首帧与音频波形提取 |
| DirectComposition | 交换链合成与逐像素透明 |
| DWM（Desktop Window Manager） | 窗口材质、圆角与系统主题交互 |
| Windows Shell COM（ShellWindows / FolderView / ShellLink） | 选中项解析与快捷方式读取 |
