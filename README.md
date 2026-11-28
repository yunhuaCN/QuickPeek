# QuickPeek

Windows 上的空格键文件预览工具：选中文件按一下空格，立即看到内容；松开空格，窗口消失。

目标是在 Windows 上复刻 macOS Quick Look 的“零等待、零负担”体验：原生 C++、进程外预览、内置常用格式、悬浮不抢焦点。

> 产品需求见 `docs/product.md`，工程技术方案见 `docs/technical.md`。

## 特性（1.0 目标）

- 资源管理器、打开/保存对话框、主流第三方文件管理器内空格触发
- 按住预览与单击切换双模式，输入框、IME、全屏游戏自动放行
- 内置图片、文本/代码、PDF、视频、音频、Office、压缩包预览，零插件可用
- Core 常驻内存 ≤ 15MB，图片首帧 P95 ≤ 250ms
- 预览进程隔离：解码器崩溃不影响主程序，关闭即回收内存
- 高 DPI、多显示器、Mica 材质、系统主题跟随

## 架构一览

```
QuickPeek.Core  ── 托盘 / 全局空格钩子 / 选中项解析 / 宿主调度（无机解码器）
      │  named pipe + duplicated file handle
QuickPeek.Host  ── 窗口 / DirectX 11 / Dear ImGui / Provider 调度 / 解码（沙箱）
```

Core 不持有任何解码器，Host 不安装全局钩子；文件以只读句柄传递，Host 拿不到路径字符串作为读取凭据。

## 目录结构

```
src/
  common/     IPC 协议、错误码、日志、字符串（无 Windows UI 依赖）
  preview/    Provider 接口与渲染契约
  providers/  image / text / pdf / media / archive / font / folder
  core/       托盘、钩子、选中项解析、Broker、配置
  host/       无边框窗口、DX11、ImGui、Provider 调度、IPC
tests/        Catch2 单元与集成测试
docs/         产品文档、技术方案、ADR
installer/    WiX MSI 与便携打包
```

## 构建

要求 Windows 10 1809+、Visual Studio 2022/2026（MSVC v143+）、CMake 3.28+、Ninja。

```powershell
# 在仓库根目录执行；脚本会载入 MSVC 环境并运行 CMake Presets
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Preset release
```

或手动：

```powershell
cmake --preset release
cmake --build --preset release
```

产物：`build/release/src/core/QuickPeek.Core.exe`、`build/release/src/host/QuickPeek.Host.exe`。

开发期可绕过 Core 直接验证 Host 渲染：

```powershell
build\release\src\host\QuickPeek.Host.exe --file "C:\path\to\sample.jpg"
```

## 可选依赖

| 选项 | 默认 | 说明 |
|---|---|---|
| `QPK_ENABLE_PDFIUM` | OFF | 下载 PDFium 预编译二进制，启用 PDF 预览 |
| `QPK_ENABLE_ARCHIVE` | OFF | 启用 libarchive 压缩包预览 |
| `QPK_BUILD_TESTS` | ON | Catch2 单元测试 |
| `QPK_WARNINGS_AS_ERRORS` | ON | `/W4 /WX` |

## 许可

MIT（发布前由法务确认最终许可证；候选方案见产品文档“开放问题”）。第三方组件许可见 `docs/third-party.md`。
