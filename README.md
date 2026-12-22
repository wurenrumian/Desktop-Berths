# Desktop Berths

简体中文 | [English](./README.en.md)

一个 Windows 11 [Windhawk](https://windhawk.net/) 插件，把**固定在任务栏上的应用**和**正在运行的应用**分开排布：

- **固定区**：左对齐任务栏下固定应用原位可见且静态化（不显示运行状态）；居中任务栏下默认隐藏（均可按模式单独切换）。
- **运行区**：所有正在运行的应用（包括已固定的）以原生任务栏按钮样式居中排布，并按所属虚拟桌面分组陈列（默认带柔和细分隔线）；居中任务栏下会与开始/搜索/任务视图整体居中。
- **右侧托盘区**：保持 Windows 11 原生位置与样式。
- 禁用或卸载插件后立即恢复原生布局；不改 Windows 固定列表，也不改 `VirtualDesktopTaskbarFilter` 注册表。

```text
[开始] [固定应用（静态，无运行指示）]     [桌面 1 运行应用 | 桌面 2 运行应用 | …]     [系统托盘]
```

## 截图

Windows 11 默认主题，左对齐任务栏（固定区在左，运行区按虚拟桌面分组居中）：

![Windows 11 默认主题，左对齐任务栏](https://raw.githubusercontent.com/wurenrumian/Desktop-Berths/main/assets/screenshots/windows-default-left.png)

Windows 11 默认主题，居中任务栏：

![Windows 11 默认主题，居中任务栏](https://raw.githubusercontent.com/wurenrumian/Desktop-Berths/main/assets/screenshots/windows-default-centered.png)

Matter 主题，居中任务栏：

![Matter 主题，居中任务栏](https://raw.githubusercontent.com/wurenrumian/Desktop-Berths/main/assets/screenshots/matter-centered.png)

## 前置条件

- Windows 11 x64 / ARM64（不支持 Windows 10）。
- 主显示器任务栏位于底部、水平（支持**左对齐**和**居中**两种任务对齐方式；竖向、靠顶/非底部或未知自定义右对齐 Start 会自动保持原生布局，无副作用）；副屏任务栏保持原生。
- **系统设置**：`设置 → 系统 → 多任务处理 → 桌面 → 在任务栏上，显示所有打开的窗口` 设为 **在所有桌面上**。

## 安装

1. 安装 [Windhawk](https://windhawk.net/)。
2. 在 Windhawk 中点击 **Create a new mod**。
3. 复制 [`mods/desktop-berths.wh.cpp`](https://github.com/wurenrumian/Desktop-Berths/blob/main/mods/desktop-berths.wh.cpp) 的全部内容，替换编辑器中的模板代码。
4. 点击 **Compile Mod** → **Exit Editing Mode**，启用 **Desktop Berths**。

（也可以从 [Releases](https://github.com/wurenrumian/Desktop-Berths/releases) 直接下载 `.wh.cpp` 文件。）

## 设置项

| 设置 | 可选值 | 默认 | 说明 |
|---|---|---|---|
| `pinnedVisibility` | `static` / `hidden` | `static` | 左对齐任务栏下的固定区：`static` 原位可见且静态化（无运行指示）；`hidden` 隐藏且不占位。 |
| `centeredPinnedVisibility` | `hidden` / `static` | `hidden` | 居中任务栏下的固定区：`hidden` 默认隐藏且不占位；`static` 紧邻开始按钮静态显示。 |
| `groupSeparator` | `line` / `gap` | `line` | 不同虚拟桌面分组之间留间距并加柔和细分隔线，或仅留间距。 |
| `separatorColor` | `auto` / `light` / `dark` | `auto` | 分隔线颜色：`auto` 跟随系统任务栏浅/深色切换，也可手动指定亮色或暗色细线。 |
| `showEmptyDesktops` | `bool` | `false` | 是否呈现空桌面（无运行窗口的虚拟桌面）：开启后保留空位槽（含组间距及分隔线）；关闭则完全隐藏。 |
| `dragToMoveDesktop` | `bool` | `true` | 拖拽运行区图标时图标跟随指针：在同一桌面组内松开可按指针位置重排（所有设置下都可用，顺序仅在本次 Explorer 运行期记住）；拖到其它桌面组的分隔区会高亮目标组，松开后将该应用在源桌面组上的窗口移动到目标虚拟桌面（若焦点原本在该应用上，则自动切过去并保持聚焦）。关闭此项只停用跨桌面移窗，同组重排仍生效。 |

## 工作方式

- **固定区与静态代理**：未运行的固定应用保留原生按钮（只隐藏 `RunningIndicator`、`ProgressIndicator`、`MultiWindowElement`，保留 `BackgroundElement` 以兼容主题）；**已运行的固定应用**把原生按钮移到中间运行区（完整保留悬停预览、跳转列表、进度条和活跃下划线），并在原固定槽位渲染一个克隆同款 `BackgroundElement` 的静态代理图标。点击代理图标会优先切回前台，跨桌面窗口通过 UI Automation `Invoke` 交由 Explorer 切换桌面并聚焦。固定区严格保持 Windows 原生顺序以对齐 `Win + 1..9`（暂不支持直接拖拽重排；如需调整固定顺序，临时禁用插件后在原生任务栏拖动即可）。静态代理与桌面克隆图标只响应左键：中键「新开实例」、悬停预览与右键跳转列表仅在原生按钮上可用。
- **运行区与分组**：包含所有运行中的应用按钮，相对整个 `Shell_TrayWnd` 宽度居中（空间不足时平滑贴靠固定区或托盘不重叠），按虚拟桌面序号升序分组；同组内保持原生顺序。
- **多窗口与降级**：多窗口应用仍按 Windows 原生分组策略合并；若同一个分组按钮（例如文件资源管理器）的窗口分布在多个虚拟桌面，则按桌面拆分显示——每个包含其窗口的桌面组各显示一个图标，其中当前桌面组（当前桌面没有窗口时取序号最小的桌面组）显示原生按钮，其余桌面组显示同款克隆图标，左键点击会切换到该桌面并聚焦对应窗口。多窗口叠层装饰（如 Matter 主题的彩色阴影）按各桌面组内实际窗口数显示：组内仅 1 个窗口时隐藏，组内 2 个及以上时原生按钮与克隆图标都显示克隆的同款装饰，跨桌面状态一目了然；窗口归属查询失败时回退 `IsWindowOnCurrentVirtualDesktop` 归入当前桌面组，仍失败则归入末尾组，不会丢按钮。
- **虚拟桌面映射与拖拽移窗**：读取与分组仅使用公开 COM 接口 `IVirtualDesktopManager`（`GetWindowDesktopId` / `IsWindowOnCurrentVirtualDesktop`）加只读注册表 `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\VirtualDesktops` 的 `VirtualDesktopIDs` / `CurrentVirtualDesktop`。**拖拽跨组移窗**（`dragToMoveDesktop`）按需懒加载内部 COM 接口（`ImmersiveShell` → `IApplicationViewCollection` + `IVirtualDesktopManagerInternal::MoveViewToDesktop` / `SwitchDesktop`，按 Windows build 匹配 IID/槽位）；跨组移窗只移动源桌面组中的窗口，该应用在其它桌面的窗口留在原处（桌面映射不可用时退回整体移动）；若原焦点就在被移动的应用上，会跟随切换到目标桌面并保持聚焦；若未来系统更新导致接口不可用，自动降级并记日志，不影响核心分组与布局。
- **刷新时机**：桌面切换通过 `CTaskBand::CurrentVirtualDesktopChanged` 即时刷新；按钮状态变化由 `TaskListButton::UpdateVisualStates` 触发；跨桌面移窗与桌面增删由每秒一次的轻量签名轮询覆盖。
- **动画与拖拽**：运行区内部（启动/关闭未固定应用、桌面分组变化、拖拽重排）保留系统原生重排动画；跨区（固定区 ↔ 运行区、固定区显示/隐藏）仅对跳区按钮重置 `Translation` 并直接落位，避免图标横跨任务栏飞移或残留旧平移量导致图标重叠。拖拽运行区按钮时仅临时接管被拖按钮的动画，图标 1:1 跟随指针、相邻按钮用原生动画让位，松开后直接落位并恢复原生动画；普通点击仍走原生点击路径。

## 与相近 Mod 的区别

- **Taskbar Split**：把固定应用和运行应用分成两个区域，支持用户自定义分区顺序并持久化拖拽重排，但不感知虚拟桌面。Desktop Berths 的核心是按虚拟桌面分组运行区（分隔线、空桌面槽位、居中布局、固定区静态代理、跨桌面拖拽移窗），并保持 Windows 原生固定顺序以对齐 `Win+1..9`；两者的布局模型不同，无法自然合并为同一组选项。
- **Taskbar collapse to running apps**：只隐藏未运行的固定图标；本插件的 `hidden` 是桌面分组布局中的一个可选模式，并与静态代理和运行区组合配合使用。
- **Taskbar Zones**：把应用排进固定分区，不提供虚拟桌面分组、居中布局、静态代理或跨桌面移窗。

## 兼容性

### Windows 11 Taskbar Styler

已对内置 54 个主题做源码扫描，并在 Windows 11 `26300` 上实测 `Matter` 与 `DockLike`。按结构特征归类如下（同一主题可能同时命中多类，故各类条目合计大于 54）：

| 级别 | 主题数 | 代表主题 | 说明 |
|---|---|---|---|
| **完全兼容** | 11 | `TranslucentTaskbar`, `TintedGlass`, `Lucent`, `SunValley`, `WinXP`, `21996Taskbar`, `Luminosity_variant_Classic`, `Luminosity_variant_Compact` | 只改颜色/模糊/透明度，零布局冲突。 |
| **自然兼容** | 27 | **`Matter`**, `Squircle`, `Bubbles`, `CleanSlate`, `Plasma`, `Fluid`, `Windows7`, `WinVista` | 单按钮瓷砖类主题。插件保留原生 `BackgroundElement` 并克隆给静态代理图标，质感一致。 |
| **部分兼容** | 22 | **`DockLike`**, `TaskbarXII`, `Surface`, `Luminosity_variant_Dock`, `LayerMicaUI`, `UltraWideFriendly`, `LiquidGlass2`, `Borderless`, `FluentGlass`, `OS26_Liquid_Glass_*`, `FrostyGlass`, `FrostedAcrylic`, `Minecraft_Hotbar` | 缩框单胶囊类主题。插件通过 `Shell_TrayWnd` 宽度 ÷ `RasterizationScale` 避免按钮挤叠，并对非对称偏移 margin 做了补偿，但主题的单一底胶囊不会自动裂成「左 + 中」两块。 |

> 以上分类按结构特征统计，个别主题同时命中多类，总数大于 54。追求最佳观感建议使用 `Matter`、`Squircle`、`TranslucentTaskbar` 等主题。

### 其他 Mod

- **不建议同时启用**会重排或缩放任务栏按钮的 mod，例如 `Taskbar Split`、`Taskbar Start Button Centered Origin` 以及开启重排/缩放的标签与图标大小 mod。
- `Virtual Desktop Preserve Taskbar Order` 与本插件都干预按钮顺序，暂未实测叠加表现。
- 兼容 Windows 11 `26300` 起将 `SystemTray.SystemTrayFrame` 内嵌进 `Taskbar.TaskbarExtensionElement` 的新视觉树结构。

## 许可与致谢

本项目采用 **[GPL-3.0](LICENSE)** 许可证发布。

部分任务栏发现、布局挂钩、view-model 桥接与指示器隐藏手法适配自以下 GPL-3.0 Windhawk 插件：

- [Taskbar Split](https://github.com/ramensoftware/windhawk-mods/blob/main/mods/taskbar-split.wh.cpp)（by Arkadiusz，GPL-3.0）
- [Taskbar App State Indicators](https://github.com/ramensoftware/windhawk-mods/blob/main/mods/taskbar-app-state-indicators.wh.cpp)（GPL-3.0）

## 构建

已使用 Windhawk 1.7.3 自带工具链（`clang++` 20，`x86_64-w64-mingw32`，`-std=c++23`）链接 `windhawk.lib` 编译通过，并在 Windows 11 build `26300` + Windhawk 1.7.3 实测运行。

本地复现编译（默认使用 `C:\Program Files\Windhawk`，输出到 `tmp/scratch/desktop-berths.dll`）：

```powershell
pwsh -NoProfile -File scripts/build.ps1
```

可用 `-WindhawkRoot` 指定 Windhawk 安装目录、`-OutFile` 指定输出路径。

变更记录见 [CHANGELOG.md](./CHANGELOG.md)。
