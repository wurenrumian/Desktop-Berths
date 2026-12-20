# Desktop Berths

一个 Windows 11 Windhawk 插件：把**固定在任务栏上的应用**与**正在运行的应用**彻底分开。

- 固定应用留在任务栏左侧原位，**不显示运行状态**（无下划线/高亮；也可配置为隐藏整个固定区）。
- 运行中的应用只出现在中间区域，保持原生任务栏按钮样式，并**按所属虚拟桌面分组陈列**（桌面 1 / 桌面 2 / …）。
- 禁用或卸载插件后立即恢复 Windows 原生布局；插件不改 Windows 固定列表，也不改 `VirtualDesktopTaskbarFilter` 注册表。

目标形态：

```text
[开始/搜索/任务视图] [固定应用（静态，无 active 指示）] | [桌面 1 运行按钮 … | 桌面 2 运行按钮 …] <弹性空间> [系统托盘]
```

## 前置条件

- Windows 11 x64（Windows 10 不支持）。
- 主显示器任务栏位于底部、水平，且任务对齐方式为**左对齐**。旋转/顶部/底部以外的任务栏、居中或靠右对齐的 Start 会检测到并保持原生布局（不生效、无副作用）；副屏任务栏保持原生。
- 系统设置：**设置 → 系统 → 多任务处理 → 桌面 → 在任务栏上，显示所有打开的窗口** 设为 **在所有桌面上**。插件只读取并布局 Explorer 暴露的按钮，不会强制修改该设置（注册表 `VirtualDesktopTaskbarFilter`）。

## 安装

1. 安装 [Windhawk](https://windhawk.net/)。
2. 在 Windhawk 中新建 mod（或用开发模式加载源码），把 [`mods/desktop-berths.wh.cpp`](mods/desktop-berths.wh.cpp) 的完整内容粘贴进去并保存/编译。
3. 启用 **Desktop Berths**。若任务栏没有立即变化，重启一次 Explorer 或等待下一次任务栏重排。

本仓库暂无远程地址，不提供自动安装链接。

## 设置

| 设置 | 值 | 默认 | 说明 |
|---|---|---|---|
| `pinnedVisibility` | `static` / `hidden` | `static` | `static`：固定应用原位可见但静态化（无运行/active 指示）；`hidden`：固定区移出可视范围、不占位。 |
| `groupSeparator` | `gap` / `line` | `gap` | 不同虚拟桌面分组之间只留间距，或间距加一条细分隔线。 |
| `showEmptyDesktops` | bool | `false` | 为没有运行窗口的虚拟桌面保留一个空位槽（含组间距）。 |

## 行为说明

- **固定区**：按 Windows 原始固定顺序排列在左侧，宽度保持原生。`static` 模式下通过 Composition 视觉透明度隐藏按钮内部的原生 `RunningIndicator`、`ProgressIndicator`、`MultiWindowElement` 与 `BackgroundElement`，点击行为仍是原生的（启动/前置/最小化）。固定应用即使正在运行也留在固定区，不会被复制到运行区（原生任务栏每个应用组只有一个按钮）。`hidden` 模式下固定按钮被排到视口外（不修改按钮的 `Visibility`，也不改 Windows 固定列表）。
- **运行区**：只包含**未固定**且正在运行的应用按钮，保持原生样式、悬停预览、跳转列表与点击行为。按钮按所属虚拟桌面序号升序分组；同组内保持 Explorer 原生顺序。
- **多窗口应用**：一个按钮对应多个窗口时，仍由 Windows 原生分组策略决定；若其窗口分布在不同虚拟桌面，整个按钮归入其中**序号最小**的桌面组（不拆按钮）。
- **无法判定归属时**：不丢按钮。窗口桌面查询失败时用 `IsWindowOnCurrentVirtualDesktop` 归入当前桌面组；仍失败或运行区信息不可用时按原生顺序归入运行区末尾。
- **虚拟桌面增减/切换/窗口移动**：桌面切换通过 `CTaskBand::CurrentVirtualDesktopChanged` 立即刷新；窗口跨桌面移动、桌面增删由每秒一次的轻量签名轮询发现并刷新；按钮状态变化由 `TaskListButton::UpdateVisualStates` 钩子触发刷新。

### 虚拟桌面映射（T-0002 结论）

采用**最少依赖未公开 ABI**的组合：

1. 窗口 → 桌面 GUID：文档化 COM 接口 `IVirtualDesktopManager::GetWindowDesktopId`（`CLSID_VirtualDesktopManager` / `IID_IVirtualDesktopManager`，`-lole32`）。实测（本机 Windows 11 build 26300.10251）创建成功，多个顶层窗口返回的 GUID 与注册表桌面列表一致；部分特殊窗口（如悬浮层/Program Manager）返回 `0x8002802B`，此时回退到同接口的 `IsWindowOnCurrentVirtualDesktop`。
2. 桌面 GUID → 顺序：只读注册表 `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\VirtualDesktops` 的 `VirtualDesktopIDs`（按顺序排列的 16 字节 GUID 数组）与 `CurrentVirtualDesktop`。注册表不可用时退化为“当前桌面组 + 末尾组”。
3. 不依赖 `IVirtualDesktopManagerInternal` 等随 Windows 版本变化 IID/vtable 的内部接口。
4. 按钮 → 窗口/固定状态：通过 Taskbar.View 的 view model（`ITaskGroup`/`ITaskItem`/`get_IsPinned`）解析；符号缺失时固定态退化为“未运行即固定”，桌面归属退化为当前桌面组/末尾组。

## 冲突与兼容性

- **不要同时启用**会重排/缩放任务栏按钮的 mod：如 **Taskbar Start Button Centered Origin**、**Taskbar Split**、Start 固定左类 mod、以及开启按钮重排/标签缩放的 Taskbar Labels / Taskbar height and icon size 等。
- **Windows 11 Taskbar Styler**：如果主题修改了 `RunningIndicator` / `BackgroundElement` 等模板元素，静态化效果可能被覆盖或冲突，需实测。
- **Virtual Desktop Preserve Taskbar Order**：与本插件都干预任务栏顺序，尚未实测，不保证可叠加。
- **Taskbar Separators**：可与 `groupSeparator=gap` 叠加但属人工分隔；与按桌面自动分组无直接收益。
- 本插件只挂接主任务栏（`Shell_TrayWnd`）的布局；副屏任务栏保持原生。

## 开发 / 构建

当前 `mods/desktop-berths.wh.cpp` 已用本机 Windhawk 1.7.3 自带编译器（clang 20，`x86_64-w64-mingw32`）以 Windhawk 编译参数完成编译并链接为 DLL；运行时行为（真实 Explorer 任务栏布局/虚拟桌面分组/视觉静态化）尚未在本 worktree 安装验证，需要按验证矩阵手动测试。
