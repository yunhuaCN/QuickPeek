# QuickPeek

Windows 上的空格键文件预览工具：选中文件按一下空格，立即看到内容；松开空格，窗口消失。

目标是在 Windows 上复刻 Quick Look 式的“零等待、零负担”体验：原生 C++、进程外预览、内置常用格式、悬浮不抢焦点。

- 产品说明：`docs/product.md`
- 技术方案：`docs/technical.md`
- 第三方组件与许可证：`docs/third-party.md`
- 打包说明：`installer/README.md`

## 特性（当前实现）

- 在资源管理器与桌面窗口内通过全局空格钩子触发预览；打开 / 保存对话框与第三方文件管理器尚未接入。
- 按住预览与单击切换双模式；输入框、IME 组合状态、密码框、全屏应用、演示模式、远程桌面、修饰键组合自动放行。
- 内置格式预览（分级说明见 `docs/product.md`）：
  - **图片**：WIC 解码，EXIF 方向校正，GIF / WebP 动图 ≤30 fps，超过 32 MP 先降采样生成底图。
  - **文本 / 代码**：编码探测（BOM → UTF-8 → GB18030 → CP1252），按行渲染、行号、Tab、长行截断、表驱动轻量高亮，提供 Ctrl+F / Ctrl+G 查找接口。
  - **Markdown**：md4c 解析；构建期缺少 md4c 时降级为纯文本；表格暂未做列宽布局。
  - **字体**：DirectWrite 内存加载、字形样张、缺字标记。
  - **文件夹**：枚举前 200 项，条目统计上限 10 万；不显示系统缩略图。
  - **PDF**：可选 PDFium 编译开关；未启用或解码失败时降级为信息卡片。
  - **压缩包**：可选 libarchive 编译开关；目录树浏览、嵌套深度 ≤3 层、条目与大小限额；未启用时降级为信息卡片。
  - **音视频**：Media Foundation 提取视频首帧与音频波形；播放、暂停、进度拖动未实现；失败或缺解码器时降级卡片。
  - **Office**：仅元数据卡片（`IPreviewHandler` 预留未启用）。
  - **未知格式**：元数据兜底卡片。
- 进程外预览：Core 常驻且不持有解码器，Host 为独立预览进程；受限令牌、Job 内存上限、只读句柄复制。
- 高 DPI（Per-Monitor V2）、多显示器、背景材质四级回退（Mica → Acrylic → Win10 模糊 → 纯色）。
- 默认无遥测；日志只记错误码、扩展名、内容哈希标签与耗时，不记路径与文件内容。

当前版本的已知缺口（音视频无播放控制、PDF 文本选择与高分块渲染、Office 处理器接入等）见 `docs/product.md` 第 11 节。

## 架构一览

```
QuickPeek.Core  ── 托盘 / 全局空格钩子 / 选中项解析 / 宿主调度（不持有解码器）
      │  named pipe + duplicated read-only file handle
QuickPeek.Host  ── 无边框窗口 / D3D11 + DirectComposition / Dear ImGui / Provider 调度 / 解码
```

Core 不持有任何解码器，Host 不安装全局钩子；文件以只读句柄传递，Host 拿不到路径字符串作为读取凭据。

## 目录结构

```
src/
  common/     IPC 协议、错误码、日志、字符串（无 Windows UI 依赖）
  preview/    Provider 接口与渲染契约
  providers/  image / text / markdown / font / folder / pdf / media / archive / office / metadata
  core/       托盘、钩子、选中项解析、Broker、配置
  host/       无边框窗口、D3D11、ImGui、Provider 调度、IPC 客户端
tests/        Catch2 单元与集成测试
docs/         产品文档、技术方案、第三方组件清单
installer/    WiX MSI 骨架、应用清单模板与打包说明
scripts/      build.ps1 构建脚本
.github/      CI 工作流配置
```

## 构建

要求 Windows 10 1809+、Visual Studio 2022/2026（MSVC v143+）、CMake 3.28+、Ninja。

### 使用脚本

```powershell
# debug 构建并运行测试
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Preset debug

# release 干净重建，跳过测试
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Preset release -Clean -NoTests
```

脚本参数：

| 参数 | 说明 |
|---|---|
| `-Preset` | `debug` / `release` / `release-pgo`，默认 `debug` |
| `-Clean` | 删除 `build/<preset>` 并以 `--fresh` 重新配置 |
| `-NoTests` | 关闭测试构建并跳过 ctest |
| `-Tests` | 强制开启测试（默认即开启） |
| `-Jobs` | 传给 `--parallel` 的并行任务数 |
| `-VsInstallPath` | 覆盖 Visual Studio 安装路径（vswhere 找不到自定义安装时使用） |

### 手动构建

```powershell
cmake --preset debug
cmake --build --preset debug --parallel
ctest --preset debug --output-on-failure
```

产物：

- `build/debug/src/core/QuickPeek.Core.exe`
- `build/debug/src/host/QuickPeek.Host.exe`
- `build/debug/tests/qpk_tests.exe`

## 开发调试

Host 可绕过 Core 直接验证渲染：

```powershell
QuickPeek.Host.exe --pipe <完整管道名> --parent-pid <pid> [--prewarm] [--file <路径>] [--probe] [--dpi <96|144|192>]
```

- `--probe --file`：打印 `probe: ok <w>x<h> dpi=<d>` 与 `probe: kind=… elapsed_ms=… foreground_change=… error=… code=…`。
- `--probe --pipe`：无 Core 时打印 `probe: pipe timeout`，退出码 1。

Core 自检入口：

```powershell
QuickPeek.Core.exe --diag <路径>
QuickPeek.Core.exe --diag-broker
```

## 可选依赖

| 选项 | 默认 | 说明 |
|---|---|---|
| `QPK_ENABLE_MARKDOWN` | ON | md4c（FetchContent）；关闭或缺失时 Markdown 降级纯文本 |
| `QPK_ENABLE_PDFIUM` | OFF | 可选 PDFium 预编译包；该包实测可下载并成功编译，关闭时 PDF 走降级卡片 |
| `QPK_ENABLE_ARCHIVE` | OFF | 可选 libarchive；本机无对应开发包，`find_package` 失败后回退 OFF，关闭时压缩包走降级卡片 |
| `QPK_BUILD_TESTS` | ON | Catch2 v3.5.4 单元与集成测试 |
| `QPK_WARNINGS_AS_ERRORS` | ON | `/W4 /WX` |

## 许可

MIT。第三方组件许可证与获取方式见 `docs/third-party.md`。
