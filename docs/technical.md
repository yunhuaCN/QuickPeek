# QuickPeek 技术方案

## 目录

- [1. 进程拓扑与职责边界](#1-进程拓扑与职责边界)
- [2. IPC 协议 qpk-1](#2-ipc-协议-qpk-1)
- [3. 安全模型](#3-安全模型)
- [4. 窗口与合成](#4-窗口与合成)
- [5. Provider 契约](#5-provider-契约)
- [6. 并发模型](#6-并发模型)
- [7. 构建系统](#7-构建系统)
- [8. 测试策略](#8-测试策略)
- [9. 日志与隐私](#9-日志与隐私)
- [10. 已知限制与后续路线](#10-已知限制与后续路线)

## 1. 进程拓扑与职责边界

QuickPeek 由两个可执行进程构成，边界严格分开：

### QuickPeek.Core（常驻进程）

- 托盘图标与全局 `WH_KEYBOARD_LL` 低级键盘钩子。
- 前台判定与放行规则：输入框、IME、密码框、全屏、演示、远程桌面、修饰键组合。
- Shell COM 选中项解析：`IShellWindows` 枚举与 `IFolderView2` 标记项读取。
- 命名管道 Broker：宿主进程调度、句柄复制、预热（prewarm）、死进程回收。
- 限制令牌与 Job 对象约束宿主内存。
- **不持有任何解码器，不缓存文件内容。**

### QuickPeek.Host（预览宿主进程）

- 无边框置顶悬浮窗口。
- D3D11 + DirectComposition 逐像素透明合成。
- Dear ImGui 界面层。
- Provider 调度与 IO 线程。
- 管道客户端，接收 Core 下发的只读句柄与显示名。
- **不安装全局钩子，不直接读取 Shell 选中状态。**

进程间只通过命名管道通信；文件以复制后的只读句柄传递，路径字符串仅作为标题栏显示名，不作为读取凭据。

## 2. IPC 协议 qpk-1

协议版本号 `qpk-1`。版本不匹配属于硬失败：Host 拒绝与另一构建版本的 Core 通信。

### 帧结构

| 字段 | 类型 | 说明 |
|---|---|---|
| magic | uint32 | 固定 `QPK1`（0x51504B31） |
| version | uint16 | 当前为 1 |
| type | uint16 | 消息类型枚举 |
| size | uint32 | 负载字节数，不含 20 字节头 |
| seq | uint64 | 请求 / 响应关联号 |

`IpcHeader` 固定 20 字节。单帧上限 `kMaxMessageSize = 64 KB`。

### 消息表

| 类型 | 方向 | 负载 | 说明 |
|---|---|---|---|
| Hello | Host → Core | pid、capabilities | 连接建立后的首条消息，上报宿主能力位 |
| OpenFile | Core → Host | 只读句柄、size、mtime、seq、flags、UTF-16 显示名 | 下发待预览文件；句柄已复制到 Host 进程 |
| Cancel | Core → Host | seq | 取消当前加载 |
| Resize | Core → Host | width、height、dpi、flags | 尺寸通知（当前 Host 忽略此消息，见已知限制） |
| Input | Core → Host | 按键 / 滚轮 / 指针事件 | 转发交互输入 |
| Ready | Host → Core | seq、ContentKind | Provider 准备就绪 |
| FirstFrame | Host → Core | seq、elapsed_ms | 首帧完成 |
| Error | Host → Core | seq、错误码、UTF-16 诊断详情 | 上报预览错误 |
| Close | Host → Core | reason | 请求关闭 |
| Heartbeat | Host → Core | frame、memory_mb | 心跳与内存上报 |
| Shutdown | Core → Host | — | 通知宿主退出 |

### OpenFile 负载

`OpenFilePayload` 包含：复制到 Host 进程的只读 `handle`、文件 `size`、`mtime`（FILETIME 转 uint64）、`seq`、`flags`（云占位 / 网络路径位）、`name_bytes`，结构体尾部跟随 UTF-16 显示名。路径不作为读取凭据，显示名仅用于标题栏。

### 结构校验

读帧时依次校验 magic、version、`size ≤ kMaxMessageSize`；`OpenFile` 与 `Error` 还会校验负载长度不小于结构体、尾部字节数为偶数 UTF-16 单位且与结构体声明的 `name_bytes` / `detail_bytes` 一致。任一校验失败返回 false 且不崩溃。

## 3. 安全模型

- **限制令牌**：Spawn 宿主进程时创建受限令牌（`CreateRestrictedToken`，`DISABLE_MAX_PRIVILEGE`），移除多余特权。
- **Job 内存约束**：宿主进程加入 Job 对象，单进程内存上限 1.5 GB（1536 MB）。
- **句柄复制**：`DuplicateHandle` 以 `DUPLICATE_SAME_ACCESS` 复制只读文件句柄；Host 拿到的句柄不携带额外写权限。
- **崩溃隔离**：解码器运行在独立 Host 进程；宿主崩溃不影响 Core。死进程由 Broker 回收，下一次预览重新调度宿主。
- **超时控制**：管道连接与 Hello 握手各有 2000 ms 超时；关闭时对宿主进程 500 ms 等待退出。
- **预热**：Broker 可拉起一个 `--prewarm` 宿主进程待命，首个预览直接复用。
- **压缩包防护**：条目数、单文件大小、压缩比、解压总量与路径穿越在纯函数层判定（见 Provider 路由与 archive_limits）。

> 注意：单次 Open 的解码器崩溃目前依赖进程级 SEH 兜底，不是逐 Open 的隔离（见已知限制）。

## 4. 窗口与合成

- 窗口扩展样式：`WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP`，不抢焦点、不走重定向位图。
- D3D11 设备优先硬件渲染；设备丢失累计两次后回退 WARP 软件设备。
- 交换链通过 `CreateSwapChainForComposition` 创建，挂到 DirectComposition 视觉树，实现逐像素透明。
- 渲染按需触发：消息循环使用 `MsgWaitForMultipleObjectsEx`，无脏标记时等待输入，不空转渲染。
- 背景材质按系统能力四级回退：Mica → Acrylic → Win10 模糊behind → 纯色。
- 圆角由 DWM `DWMWA_WINDOW_CORNER_PREFERENCE` 设置为系统圆角。
- DPI 走 Per-Monitor V2；窗口尺寸在 480×320 与 1280×860 之间按工作区 70% 夹取。

## 5. Provider 契约

`IPreviewProvider` 是所有格式预览的统一接口：

- `CanHandle(request)`：纯函数判定，不做文件 IO、不分配。
- `Open(request, host)`：在 Host IO 线程执行，禁止触碰 D3D11 与 ImGui。
- `Render(draw_list, content)`：在 Host UI 线程执行，禁止文件 IO。
- `OnInput(event)`：交互输入转发。
- `Suspend()`：释放当前占用的资源。
- `Close()`：关闭并清理状态。
- `Kind()`：返回 `ContentKind`。

### 路由顺序（首匹配胜出）

Image → Pdf → Media → Archive → Font → Folder → Office → Markdown → Text → Metadata。

Metadata 兜底恒为真，`SelectProvider` 对任何请求都不返回空指针。Markdown 排在 Text 之前，保证 `.md` 进入渲染器而不是纯文本视图。

### 生命周期与序号

- 每个异步任务观察 `seq`；过期结果直接丢弃。
- 新 Open 到来时先关闭旧 Provider 状态。
- Provider 通过 `IPreviewHost` 回调请求重绘、更新状态栏、上报错误、设置内容尺寸、上传 BGRA 纹理；D3D11 设备由 Host 持有，Provider 不直接创建设备。

## 6. 并发模型

- **UI 线程**：窗口消息、ImGui 渲染、Provider `Render` / `OnInput`。
- **单 IO 线程**：Provider `Open`、文件读取、解码准备；结果通过 `PostMessage` 编组回 UI 线程。
- **Core 线程**：消息循环 + 钩子回调 + Broker 调度；管道事件与定时器在同一循环内处理。
- 跨线程只传递值类型消息与句柄，不共享 Provider 对象指针到 IO 线程之外。

## 7. 构建系统

- 最低 CMake 3.28，C++20，目标平台 Windows 10 1809+。
- 预设：`debug`（Debug）、`release`（RelWithDebInfo）、`release-pgo`（占位）。
- 编译器选项：MSVC `/W4 /permissive- /utf-8 /EHsc`，`QPK_WARNINGS_AS_ERRORS` 开启时 `/WX`。
- 依赖通过 `FetchContent` 获取：
  - Dear ImGui v1.91.8（UI 绘制，DX11 + Win32 后端）。
  - md4c master（Markdown 解析，`QPK_ENABLE_MARKDOWN`，默认 ON）。
  - Catch2 v3.5.4（测试，`QPK_BUILD_TESTS`，默认 ON）。
- 可选组件：
  - `QPK_ENABLE_PDFIUM`（默认 OFF）：PDFium 预编译包；下载或布局不完整时降级 OFF 并告警，默认离线构建仍可成功。
  - `QPK_ENABLE_ARCHIVE`（默认 OFF）：libarchive；`find_package` 未找到时降级 OFF 并告警。
- 产物：`build/<preset>/src/core/QuickPeek.Core.exe`、`build/<preset>/src/host/QuickPeek.Host.exe`、`build/<preset>/tests/qpk_tests.exe`。

### 命令行自检入口

- Host：`QuickPeek.Host.exe --pipe <完整管道名> --parent-pid <pid> [--prewarm] [--file <路径>] [--probe] [--dpi <96|144|192>]`。
  - `--probe --file` 打印 `probe: ok <w>x<h> dpi=<d>` 与 `probe: kind=… elapsed_ms=… foreground_change=… error=… code=…`。
  - `--probe --pipe` 在无 Core 时打印 `probe: pipe timeout`，退出码 1。
- Core：`QuickPeek.Core.exe --diag <path>`、`--diag-broker`。

## 8. 测试策略

- 框架：Catch2 v3.5.4，通过 `catch_discover_tests` 注册到 CTest，`ctest --preset debug` 执行。
- 测试目标 `qpk_tests` 链接真实的 `qpk_common` 与 `qpk_providers` 静态模块。
- 覆盖范围：
  - Provider 路由优先级与 `ContentKind` 选择。
  - 路径词法规范化（长路径、UNC、设备前缀、`..` 折叠、扩展名、尾随点 / 空格、斜杠混用）。
  - `.lnk` 快捷方式解析（运行时经 IShellLinkW 创建临时链接）。
  - 编码识别与宽字符往返（ASCII、UTF-8、UTF-8 BOM、UTF-16LE BOM、GBK、CP1252）。
  - 压缩包限额与路径穿越纯函数判定。
  - Win32 / HRESULT 错误码映射与中英文案非空。
  - qpk-1 编解码往返与结构校验拒绝路径。
- 测试不启动窗口、不创建真实解码会话；快捷方式用例自行初始化并释放 COM。

## 9. 日志与隐私

- 日志级别：Error / Warning / Info / Debug，默认 Warning。
- 单文件 2 MB，滚动保留 5 个备份；目录 `%LOCALAPPDATA%\QuickPeek\logs\`。
- 记录字段：错误码、扩展名、内容前 64 KB 的 FNV-1a 哈希标签、耗时、消息类型。
- 不记录完整路径、文件名、文件内容；不可读文件的回退标签同样不含路径明文。
- 默认无网络遥测。

## 10. 已知限制与后续路线

当前版本未实现或仅部分实现的能力：

- 音视频仅首帧与波形，无播放 / 暂停 / 进度拖动。
- PDF >200% 分块重绘与文本选择高亮未实现。
- 文件夹无系统缩略图。
- Office 仅元数据卡片，`IPreviewHandler` 未启用。
- ICC → sRGB 色彩转换未接入。
- Latin-1 与 GBK 四字节级歧义按规格顺序归 GB18030。
- Markdown 表格无列宽布局。
- Host 忽略 Core 的 `Resize` 消息。
- 跨屏拖动 DPI 切换未做交互验证。
- 崩溃隔离为进程级 SEH 兜底，非逐 Open 隔离。

后续路线（未排期，不构成当前版本承诺）：逐 Open 隔离、音视频播放控制、PDF 文本选择与高分块渲染、Office 预览处理器接入、跨屏 DPI 切换验证。
