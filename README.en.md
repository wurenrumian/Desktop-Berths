# Desktop Berths

[简体中文](./README.md) | English

A Windows 11 [Windhawk](https://windhawk.net/) mod that separates **pinned taskbar apps** from **running apps**:

- **Pinned zone**: with a left-aligned taskbar, pinned apps stay in place and are made static (no running indicator); with a centered taskbar they are hidden by default (both modes can be toggled separately).
- **Running zone**: all running apps (including pinned ones) are shown with native taskbar button styling, centered, and grouped by virtual desktop (with a soft hairline separator by default); on a centered taskbar the whole strip stays centered with Start/Search/Task View.
- **System tray**: keeps the native Windows 11 position and styling.
- Disabling or uninstalling the mod restores the native layout immediately; it does not modify the Windows pinned list or the `VirtualDesktopTaskbarFilter` registry value.

```text
[Start] [Pinned apps (static, no running indicator)]     [Desktop 1 running | Desktop 2 running | ...]     [System tray]
```

## Screenshots

Windows 11 default theme, left-aligned taskbar (pinned zone on the left, running zone centered and grouped by virtual desktop):

![Windows 11 default theme, left-aligned taskbar](https://raw.githubusercontent.com/wurenrumian/Desktop-Berths/main/assets/screenshots/windows-default-left.png)

Windows 11 default theme, centered taskbar:

![Windows 11 default theme, centered taskbar](https://raw.githubusercontent.com/wurenrumian/Desktop-Berths/main/assets/screenshots/windows-default-centered.png)

Matter theme, centered taskbar:

![Matter theme, centered taskbar](https://raw.githubusercontent.com/wurenrumian/Desktop-Berths/main/assets/screenshots/matter-centered.png)

## Requirements

- Windows 11 x64 or ARM64 (Windows 10 is not supported).
- Primary taskbar at the bottom and horizontal (supports **Left** and **Centered** alignment; vertical, top, or unknown custom right-aligned Start keeps the native layout without side effects); secondary taskbars stay native.
- **Windows setting**: `Settings → System → Multitasking → Desktops → On the taskbar, show all open windows` set to **On all desktops**.

## Installation

1. Install [Windhawk](https://windhawk.net/).
2. Click **Create a new mod** in Windhawk.
3. Copy the full contents of [`mods/desktop-berths.wh.cpp`](https://github.com/wurenrumian/Desktop-Berths/blob/main/mods/desktop-berths.wh.cpp) and replace the template code in the editor.
4. Click **Compile Mod** → **Exit Editing Mode**, then enable **Desktop Berths**.

(Alternatively, download the `.wh.cpp` file from [Releases](https://github.com/wurenrumian/Desktop-Berths/releases).)

## Settings

| Setting | Values | Default | Description |
|---|---|---|---|
| `pinnedVisibility` | `static` / `hidden` | `static` | Pinned zone on a left-aligned taskbar: `static` keeps it in place without running indicators; `hidden` hides it and reclaims the space. |
| `centeredPinnedVisibility` | `hidden` / `static` | `hidden` | Pinned zone on a centered taskbar: `hidden` by default; `static` shows it next to Start. |
| `groupSeparator` | `line` / `gap` | `line` | Spacing plus a soft hairline between virtual-desktop groups, or spacing only. |
| `separatorColor` | `auto` / `light` / `dark` | `auto` | Separator color: `auto` follows the system taskbar light/dark theme, or pick a fixed light/dark line. |
| `showEmptyDesktops` | `bool` | `false` | Show placeholder slots (spacing and separators included) for virtual desktops with no running windows; off hides them completely. |
| `dragToMoveDesktop` | `bool` | `true` | While dragging a running-zone icon: dropping it within the same desktop group reorders the group (available in every mode, order remembered until Explorer restarts); dragging over another desktop group highlights it and dropping moves the app's windows from the source desktop group to the target desktop (focus follows if the moved app was focused). Turning this off only disables cross-desktop moving; same-group reordering keeps working. |

## How it works

- **Pinned zone & static proxies**: closed pinned apps keep their native button (only `RunningIndicator`, `ProgressIndicator`, and `MultiWindowElement` are hidden; `BackgroundElement` is kept for theme compatibility). A **running pinned app** moves its native button to the centered running zone (keeping hover previews, jump lists, progress bars, and active underline) while a static proxy icon that clones the same themed `BackgroundElement` stays in the original pinned slot. Clicking the proxy brings the app to the foreground; windows on another virtual desktop are switched via UI Automation `Invoke` handled by Explorer. The pinned zone strictly follows Windows' native order to match `Win + 1..9` (in-place pinned reordering is not supported yet; temporarily disable the mod to reorder pins natively). Static proxies and per-desktop clone icons only handle left clicks: middle-click (new instance), hover previews, and right-click jump lists are available on the native button.
- **Running zone & grouping**: contains every running app button, centered relative to the full `Shell_TrayWnd` width (clamping beside the pinned zone or tray when space is tight), grouped in ascending virtual desktop order; order within a group stays native.
- **Multi-window apps & fallback**: multi-window apps stay grouped as Windows normally does; if a single grouped button (for example File Explorer) has windows on several virtual desktops, it is split across those desktop groups: each matching desktop group shows an icon, with the native button in the current desktop's group (lowest desktop index when the current desktop has no window) and clickable clone icons in the other groups. Left-clicking a clone switches to that desktop and focuses its window. The multi-window accent backing (for example the colored shadow in Matter) follows each desktop slice: hidden when that slice has only one window, and cloned behind clone icons when it has two or more, so the per-desktop state is visible at a glance. If the desktop lookup fails, the button falls back to `IsWindowOnCurrentVirtualDesktop` (current desktop group) and then to the trailing group, so no button is dropped.
- **Virtual desktop mapping & drag-to-move**: reading and grouping only use the documented `IVirtualDesktopManager` COM interface (`GetWindowDesktopId` / `IsWindowOnCurrentVirtualDesktop`) plus the read-only registry values `VirtualDesktopIDs` / `CurrentVirtualDesktop` under `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\VirtualDesktops`. **Drag-to-move across groups** (`dragToMoveDesktop`) lazily loads internal COM interfaces on demand (`ImmersiveShell` → `IApplicationViewCollection` + `IVirtualDesktopManagerInternal::MoveViewToDesktop` / `SwitchDesktop`, matching IID/slots by Windows build). Moving across groups only moves the windows on the source desktop group; windows of the same app on other desktops stay where they are (falling back to moving all windows when desktop mapping is unavailable). If the focused window belongs to the moved app, focus follows to the target desktop. If a future Windows update breaks those interfaces, drag-to-move degrades gracefully with a log entry, without affecting core grouping or layout.
- **Refresh timing**: desktop switches refresh immediately via `CTaskBand::CurrentVirtualDesktopChanged`; button state changes are driven by `TaskListButton::UpdateVisualStates`; cross-desktop window moves and desktop add/remove are covered by a once-per-second lightweight signature poll (cached desktop groups, re-checked with `IVirtualDesktopManager` every second and fully refreshed every 5 seconds).
- **Animations & dragging**: inside the running zone (launching/closing unpinned apps, group changes, drag reordering) native taskbar reorder animations are preserved; cross-zone moves (pinned ↔ running, pinned shown ↔ hidden) reset `Translation` and snap only the moved button to its slot, avoiding icons flying across the taskbar or stale translations causing overlap. Dragging a running-zone button temporarily takes over only that button's animation: the icon follows the pointer 1:1, neighbours make room with native animations, and releasing snaps it into place and restores native animations; normal clicks still use the native click path.

## Differences from similar mods

- **Taskbar Split**: splits pinned and running apps into two zones with user-defined zone order and persistent drag reordering, but has no virtual-desktop awareness. Desktop Berths is built around per-virtual-desktop running groups (separators, optional empty desktop slots, centered layout, static pinned launchers and drag-to-move windows between desktops) while keeping Windows' native pinned order for `Win+1..9`; the two layout models do not combine into one set of options.
- **Taskbar collapse to running apps**: only hides closed pinned icons; hiding pinned apps is one optional mode here, tied to the desktop grouping and proxy launchers.
- **Taskbar Zones**: sorts apps into fixed zones without virtual-desktop grouping, centered layout, proxies or move-to-desktop.

## Compatibility

### Windows 11 Taskbar Styler

Scanned the source of 54 built-in themes and tested `Matter` and `DockLike` on Windows 11 `26300`. Themes are classified by structural features below (a theme may match multiple classes, so the entries sum to more than 54):

| Level | Themes | Examples | Notes |
|---|---|---|---|
| **Fully compatible** | 11 | `TranslucentTaskbar`, `TintedGlass`, `Lucent`, `SunValley`, `WinXP`, `21996Taskbar`, `Luminosity_variant_Classic`, `Luminosity_variant_Compact` | Color/blur/opacity only; no layout conflict. |
| **Naturally compatible** | 27 | **`Matter`**, `Squircle`, `Bubbles`, `CleanSlate`, `Plasma`, `Fluid`, `Windows7`, `WinVista` | Single-button tile themes. The mod keeps the native `BackgroundElement` and clones it for static proxy icons, so the look matches. |
| **Partially compatible** | 22 | **`DockLike`**, `TaskbarXII`, `Surface`, `Luminosity_variant_Dock`, `LayerMicaUI`, `UltraWideFriendly`, `LiquidGlass2`, `Borderless`, `FluentGlass`, `OS26_Liquid_Glass_*`, `FrostyGlass`, `FrostedAcrylic`, `Minecraft_Hotbar` | Shrink-frame single-pill themes. The mod uses `Shell_TrayWnd` width ÷ `RasterizationScale` to avoid crowded/overlapping buttons and compensates asymmetric margin offsets, but a single themed capsule does not split into "left + middle" pills. |

> Based on structural analysis; some themes match multiple classes. `Matter`, `Squircle`, `TranslucentTaskbar` and similar themes are recommended for the best look.

### Other mods

- **Not recommended together with** mods that rearrange or resize taskbar buttons, such as `Taskbar Split`, `Taskbar Start Button Centered Origin`, or label/icon-size mods that reorder or scale buttons.
- `Virtual Desktop Preserve Taskbar Order` also interferes with button order; it has not been tested together yet.
- Compatible with the Windows 11 `26300+` visual tree where `SystemTray.SystemTrayFrame` is hosted inside a `Taskbar.TaskbarExtensionElement`.

## License & Credits

Released under **[GPL-3.0](LICENSE)**.

Taskbar discovery, layout hooks, view-model bridging, and indicator suppression are adapted from these GPL-3.0 Windhawk mods:

- [Taskbar Split](https://github.com/ramensoftware/windhawk-mods/blob/main/mods/taskbar-split.wh.cpp) (by Arkadiusz, GPL-3.0)
- [Taskbar App State Indicators](https://github.com/ramensoftware/windhawk-mods/blob/main/mods/taskbar-app-state-indicators.wh.cpp) (GPL-3.0)

## Building

Compiled and linked with Windhawk 1.7.3's bundled toolchain (`clang++` 20, `x86_64-w64-mingw32`, `-std=c++23`) against `windhawk.lib`, and tested on Windows 11 build `26300` with Windhawk 1.7.3.

Reproduce the build locally (defaults to `C:\Program Files\Windhawk`, output in `tmp/scratch/desktop-berths.dll`):

```powershell
pwsh -NoProfile -File scripts/build.ps1
```

Use `-WindhawkRoot` to point at a different Windhawk install and `-OutFile` to choose the output path.

See [CHANGELOG.md](./CHANGELOG.md) for changes.
