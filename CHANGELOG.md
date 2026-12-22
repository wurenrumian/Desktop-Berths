# Changelog

## [0.1.13] - 2026-12-22

### Fixed
- 签名轮询每秒重新解析运行中按钮的窗口与各桌面组窗口数，不再依赖 5 秒缓存或总数捷径；同一桌面组内新开/关闭窗口后，多窗口叠层阴影会在 1 秒内按该桌面组实际窗口数刷新（避免单窗口时隐藏的 `MultiWindowElement` 一直不恢复）。

## [0.1.12] - 2026-12-22

### Fixed
- Re-assert the hidden native `MultiWindowElement` on every
  `TaskListButton::UpdateVisualStates` call. Activation/hover/view-model
  visual-state transitions could re-show the accent backing on a split
  button's native slot even while that desktop slice still had one window.

## [0.1.11] - 2026-12-22

### Fixed
- Multi-desktop grouped buttons now refresh immediately when a window is added
  or removed in one desktop group: `TaskListButton::UpdateVisualStates` checks
  the group's window count, and the layout signature now includes per-desktop
  window counts (previously only the set of occupied desktops was compared, so
  a second window in an already-occupied desktop group waited for the next
  unrelated refresh).

## [0.1.10] - 2026-12-22

### 克隆图标多窗口提示

- 拆分到非当前桌面组的克隆图标，当该桌面组内实际有 2 个及以上窗口时，克隆原生按钮的 `MultiWindowElement`（如 Matter 主题的彩色叠层阴影）并绘制在图标背后；组内只有 1 个窗口时仍不显示。
- 原生按钮与克隆图标的多窗口提示统一按各自桌面组内的窗口数决定：单窗口桌面组隐藏，多窗口桌面组显示，跨桌面时状态一眼可辨。
- README（中/英/内嵌）与版本号同步更新为 0.1.10。

## [0.1.9] - 2026-12-22

### 多桌面拆分显示修正

- 拆分后的原生按钮按所在桌面组内的窗口数判断：组内仅 1 个窗口时，隐藏 Windows 的 `MultiWindowElement`（如 Matter 主题的彩色阴影/叠层装饰），不再把整个跨桌面分组的窗口数误显示到单个桌面图标上；同组内有 2 个及以上窗口时保留该装饰。
- 克隆图标槽位不绘制多窗口装饰；拆分结束或窗口数变化后恢复原生显示；重置/卸载时恢复被隐藏的视觉元素透明度。
- README（中/英/内嵌）与版本号同步更新为 0.1.9。

## [0.1.8] - 2026-12-22

### 多桌面多窗口应用

- 同一个分组任务栏按钮（如文件资源管理器）的窗口分布在多个虚拟桌面时，按桌面拆分显示：每个包含其窗口的桌面组各显示一个图标，当前桌面组（当前桌面没有窗口时取序号最小的桌面组）显示原生按钮，其余桌面组显示同款克隆图标。
- 克隆图标左键点击会定位到对应桌面的窗口；若目标窗口不在当前桌面，会先切换虚拟桌面（内部 COM 不可用时回退 UI Automation `Invoke`）。
- 跨桌面拖拽移窗只移动源桌面组中的窗口，同一应用在其它桌面的窗口留在原处；桌面映射不可用时退回移动全部窗口。
- README（中/英/内嵌）、设置说明与版本号同步更新为 0.1.8。

## [0.1.7] - 2026-12-21

### 安全与稳定性

- `Wh_ModSettingsChanged` 不再在 Windhawk Engine 线程直接清理缓存，改由 UI 线程处理 `RefreshMessage` 时失效，消除与布局/状态 hook 并发访问 `unordered_map` 的数据竞争。
- 持有强 WinRT/XAML/Composition 引用的全局改为 `[[clang::no_destroy]] std::optional<...>`，避免 Explorer 退出/注销时全局析构访问已拆解的 XAML/COM；强引用统一在 UI 线程 `ResetRuntimeState` 通过 `reset()` 显式释放，并去掉 `Wh_ModUninit` 中在 Engine 线程清理这些缓存的代码。
- 修复指针 hook 在原始函数为空时反向调用空指针的问题；更新/取消类 hook 先判空再分流线程。
- 卸载恢复消息改为最多 5 次重试（每次 2 秒），减少任务栏 UI 线程瞬时繁忙导致恢复失败后残留 overlay/抑制状态；窗口已销毁时跳过跨线程移除 subclass；代理按钮指针事件改为保存 `event_token` 并在 `Cleanup()` 中解绑。
- `TaskbarXamlRoot` 的 vtable 槽扫描改用 `ReadProcessMemory` 安全读取；`GetTaskItemWindow`/group 项补空指针检查；`TaskListButtonElementFromSelf` 与 `UpdateVisualStates` hook 补空保护。
- 移除 `EnsureVDM` 中会重复累积的 `CoInitializeEx` 回退并缓存失败结果；调用方均已运行在初始化过 COM 的任务栏线程。
- 定时器 ID 改为模块内唯一地址派生，避免覆盖 Explorer 或其它插件的 `WM_TIMER`。
- 新增 ARM64 `TaskbarHost::FrameHeight` 解码分支（参考 `taskbar-multirow`），README 支持架构更新为 x64 / ARM64。
- 缓存补齐对象身份校验（`g_suppressed`、`g_proxyVisualCache`、`g_buttonInfoCache`），避免按钮地址复用命中旧条目；布局容器改为任务栏线程全局，避免 `thread_local` 卸载泄漏。
- README（中/英/内嵌）补充与 Taskbar Split / Taskbar collapse to running apps / Taskbar Zones 的区别，以及 `dragToMoveDesktop` 关闭后同组重排仍生效、重启 Explorer 后重置的说明。
- README 新增三张裁剪后的任务栏截图（`assets/screenshots/`）：Windows 默认主题左对齐、Windows 默认主题居中、Matter 主题居中；并同步到 mod 内嵌 `==WindhawkModReadme==`。

## [0.1.6] - 2026-12-21

### 修复与健壮性

- 修复 `taskButtons` 扩容可能使已收集的 `ButtonInfo*` 失效的问题（预分配 `children.size() + 1`）。
- 卸载时向任务栏线程发送恢复消息改用 `SendMessageTimeoutW`（2 秒超时），避免插件禁用/卸载卡死。
- 安装 `UIElement::Arrange` 挂钩前校验 vtable 槽位确实位于 `Windows.UI.Xaml.dll` 的可执行内存，未知系统更新时保持原生布局。
- 拖拽重排记忆改以虚拟桌面 GUID 为键，桌面重排/删除后不会串到其它桌面。

### 性能

- 每秒签名轮询不再全量重解析 view-model：命中缓存时仅用 `IVirtualDesktopManager` 复查已缓存窗口的桌面归属，每 5 秒做一次完整刷新；系统主题切换也纳入签名。
- `TaskListButton::UpdateVisualStates` 在按钮元素与运行状态未变且缓存有效时直接短路；失效状态表改为定期清理。
- 固定区指示器查找每个按钮只扫描一次视觉树；代理图标的图标、瓷砖样式与工具提示按按钮 + 缓存代次缓存。

### 文档与工程

- 明确记录静态代理图标仅支持左键（中键/右键行为在运行区原生按钮上可用）与跨桌面拖拽按应用整体移动全部窗口。
- 兼容性表格计数说明修正；新增英文 README、`CHANGELOG.md`、`.clang-format` 与 `scripts/build.ps1` 本地构建脚本。

## [0.1.5] - 2026-12-21

- 支持居中任务栏，新增 `centeredPinnedVisibility` 设置。
- 修复拖拽落位的 `Offset.x` / `Translation` 残留。
- 合并空桌面占位设置。
- 移除固定区纯视觉拖拽，保持 `Win+1..9` 与固定顺序一致。

## [0.1.4] - 2026-12-21

- 运行区拖拽改为指针事件 hook：同组实时重排、跨组高亮并移窗、松开后缓动落位。

## [0.1.3] - 2026-12-21

- 修复 `hidden` 模式图标重叠与残留平移量，恢复运行区内部原生重排动画。

## [0.1.2] - 2026-12-20

- 新增 `SnapElementOffsetX()`，修复关闭应用后固定按钮旧坐标造成的大 gap。
- 补充 `// Taskbar.View.dll` 注释以满足上游 mod 仓库校验。

## [0.1.1] - 2026-12-20

- 抑制跨区滑动动画，新增 `dragToMoveDesktop` 跨桌面拖拽移窗与焦点跟随。

## [0.1.0] - 2026-12-20

- 初始发布（GPL-3.0）：固定区静态/隐藏、运行区按虚拟桌面分组居中、分隔线/间距与空桌面设置、Taskbar Styler 主题适配。
