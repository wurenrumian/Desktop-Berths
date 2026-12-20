// ==WindhawkMod==
// @id              desktop-berths
// @name            Desktop Berths
// @description     Keeps pinned apps static on the left and groups running apps in the middle by virtual desktop (Windows 11).
// @version         0.1.0
// @author          Desktop Berths contributors
// @include         explorer.exe
// @architecture    x86-64
// @compilerOptions -lcomctl32 -lole32 -loleaut32 -lruntimeobject
// @license         GPL-3.0
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Desktop Berths

Keeps pinned taskbar apps in place on the left with **no running/active
indicator** (or hides the pinned section entirely), and places running
**unpinned** apps in the middle, grouped by the virtual desktop each app's
window belongs to.

Requires:
- Windows 11, primary horizontal taskbar, left-aligned Start.
- Settings > System > Multitasking > Desktops > "On the taskbar, show all
  open windows" = **All desktops** (the mod does not change this setting).

Disabling the mod immediately restores the native layout. The mod does not
change the Windows pinned list or the VirtualDesktopTaskbarFilter registry
value.

Do not combine with mods that also reposition or resize taskbar buttons
(such as Taskbar Start Button Centered Origin, Taskbar Split, or taskbar
label/icon-size mods that re-arrange the task list).
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- pinnedVisibility: static
  $name: Pinned apps
  $description: Keep pinned apps visible on the left without running indicator, or hide them.
  $options:
  - static: Visible (static, no running indicator)
  - hidden: Hidden
- groupSeparator: gap
  $name: Desktop group separator
  $description: How groups of running apps for different virtual desktops are separated.
  $options:
  - gap: Gap
  - line: Gap and line
- showEmptyDesktops: false
  $name: Reserve space for desktops without running apps
  $description: Keep a placeholder slot for every virtual desktop, including empty ones.
*/
// ==/WindhawkModSettings==

// Copyright (c) 2026 Desktop Berths contributors
//
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 3 as published
// by the Free Software Foundation. This program is distributed WITHOUT ANY
// WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
// FOR A PARTICULAR PURPOSE. See https://www.gnu.org/licenses/gpl-3.0.html.
//
// Taskbar discovery (CTaskBand/TaskbarHost/XamlRoot), system-button
// identification, XAML arrange positioning, the TaskListButton running-state
// hook and the taskbar-window subclass/refresh technique are adapted from
// Taskbar Split (v0.3.22) by Arkadiusz, GPL-3.0:
// https://github.com/ramensoftware/windhawk-mods/blob/main/mods/taskbar-split.wh.cpp
//
// TaskListButton view-model bridge (window list and IsPinned), and hiding
// native running/progress/multi-window elements through composition visual
// opacity, are adapted from Taskbar App State Indicators, GPL-3.0:
// https://github.com/ramensoftware/windhawk-mods/blob/main/mods/taskbar-app-state-indicators.wh.cpp
//
// Virtual desktop mapping uses only the documented
// IVirtualDesktopManager (GetWindowDesktopId / IsWindowOnCurrentVirtualDesktop)
// plus the ordered VirtualDesktopIDs/CurrentVirtualDesktop registry values;
// no undocumented build-specific COM vtable layouts.

#include <windhawk_utils.h>

#undef GetCurrentTime
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/base.h>

#define WH_WINRT_WINUI2
#include <winrt/Microsoft.UI.Xaml.Controls.h>

#include <algorithm>
#include <atomic>
#include <climits>
#include <cstring>
#include <cwchar>
#include <functional>
#include <inspectable.h>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include <objbase.h>

using namespace winrt::Windows::UI::Xaml;
namespace media = winrt::Windows::UI::Xaml::Media;
namespace wuc = winrt::Windows::UI::Composition;

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

struct Settings {
    std::atomic<bool> pinnedHidden{false};
    std::atomic<bool> separatorLine{false};
    std::atomic<bool> showEmptyDesktops{false};
};

Settings g_settings;
std::atomic<bool> g_unloading{false};
std::atomic<bool> g_layoutActive{false};
std::atomic<HWND> g_taskbarWindow{nullptr};
std::atomic<bool> g_taskbarSubclassed{false};

void LoadSettings() {
    PCWSTR vis = Wh_GetStringSetting(L"pinnedVisibility");
    g_settings.pinnedHidden.store(vis && wcscmp(vis, L"hidden") == 0);
    if (vis) Wh_FreeStringSetting(vis);

    PCWSTR sep = Wh_GetStringSetting(L"groupSeparator");
    g_settings.separatorLine.store(sep && wcscmp(sep, L"line") == 0);
    if (sep) Wh_FreeStringSetting(sep);

    g_settings.showEmptyDesktops.store(Wh_GetIntSetting(L"showEmptyDesktops") != 0);
}

// ---------------------------------------------------------------------------
// Virtual desktop mapping (documented IVirtualDesktopManager + registry)
// ---------------------------------------------------------------------------

struct IVirtualDesktopManagerCompat : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE IsWindowOnCurrentVirtualDesktop(
        HWND topLevelWindow,
        BOOL* onCurrentDesktop) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetWindowDesktopId(
        HWND topLevelWindow,
        GUID* desktopId) = 0;
    virtual HRESULT STDMETHODCALLTYPE MoveWindowToDesktop(
        HWND topLevelWindow,
        REFGUID desktopId) = 0;
};

static const CLSID kClsidVirtualDesktopManager = {
    0xAA509086, 0x5CA9, 0x4C25, {0x8F, 0x95, 0x58, 0x9D, 0x3C, 0x07, 0xB4, 0x8A}};
static const IID kIidVirtualDesktopManager = {
    0xA5CD92FF, 0x29BE, 0x454C, {0x8D, 0x04, 0xD8, 0x28, 0x79, 0xFB, 0x3F, 0x1B}};

IVirtualDesktopManagerCompat* g_vdm = nullptr;

bool EnsureVDM() {
    if (g_vdm) return true;
    HRESULT hr = CoCreateInstance(kClsidVirtualDesktopManager, nullptr,
                                  CLSCTX_INPROC_SERVER, kIidVirtualDesktopManager,
                                  reinterpret_cast<void**>(&g_vdm));
    if (FAILED(hr) || !g_vdm) {
        // Explorer's taskbar thread normally has COM initialized; try once.
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        hr = CoCreateInstance(kClsidVirtualDesktopManager, nullptr,
                              CLSCTX_INPROC_SERVER, kIidVirtualDesktopManager,
                              reinterpret_cast<void**>(&g_vdm));
    }
    if (FAILED(hr) || !g_vdm) {
        g_vdm = nullptr;
        static std::atomic<bool> logged;
        if (!logged.exchange(true)) {
            Wh_Log(L"IVirtualDesktopManager unavailable (hr=0x%08X); "
                   L"running buttons fall back to the current desktop group",
                   static_cast<unsigned>(hr));
        }
        return false;
    }
    return true;
}

void ReleaseVDM() {
    if (g_vdm) {
        g_vdm->Release();
        g_vdm = nullptr;
    }
}

struct DesktopList {
    std::vector<GUID> ids;
    bool hasCurrent = false;
    GUID current{};

    int CurrentIndex() const {
        if (!hasCurrent) return -1;
        for (size_t i = 0; i < ids.size(); ++i) {
            if (IsEqualGUID(ids[i], current)) return static_cast<int>(i);
        }
        return -1;
    }
};

DesktopList ReadDesktopList() {
    DesktopList list;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VirtualDesktops",
                      0, KEY_READ, &key) != ERROR_SUCCESS) {
        return list;
    }

    BYTE buffer[1024];
    DWORD size = sizeof(buffer);
    DWORD type = 0;
    if (RegQueryValueExW(key, L"VirtualDesktopIDs", nullptr, &type, buffer,
                         &size) == ERROR_SUCCESS &&
        type == REG_BINARY && size >= 16) {
        for (DWORD offset = 0; offset + 16 <= size; offset += 16) {
            GUID id;
            memcpy(&id, buffer + offset, sizeof(GUID));
            list.ids.push_back(id);
        }
    }

    size = sizeof(buffer);
    type = 0;
    if (RegQueryValueExW(key, L"CurrentVirtualDesktop", nullptr, &type, buffer,
                         &size) == ERROR_SUCCESS &&
        type == REG_BINARY && size == 16) {
        memcpy(&list.current, buffer, sizeof(GUID));
        list.hasCurrent = true;
    }

    RegCloseKey(key);
    return list;
}

int DesktopIndexOf(const DesktopList& list, const GUID& id) {
    for (size_t i = 0; i < list.ids.size(); ++i) {
        if (IsEqualGUID(list.ids[i], id)) return static_cast<int>(i);
    }
    return -1;
}

// Group key used for the current desktop when the registry order is not
// available. With a registry list, the real desktop index is used instead.
constexpr int kCurrentFallbackGroupKey = 0;
// Group key for buttons whose windows do not map to any known desktop yet.
// Ordered after every registry desktop.
constexpr int kTailGroupKey = INT_MAX;

int CurrentGroupKey(const DesktopList& list) {
    int index = list.CurrentIndex();
    return index >= 0 ? index : kCurrentFallbackGroupKey;
}

// Returns the desktop group key for a button's windows. Never drops a
// button: unknown windows fall back to the current desktop group and
// unresolved windows to the tail group.
int DesktopGroupForWindows(const std::vector<HWND>& windows,
                           const DesktopList& list) {
    bool haveVDM = EnsureVDM();
    if (haveVDM) {
        int best = INT_MAX;
        for (HWND hwnd : windows) {
            if (!hwnd) continue;
            GUID desktopId{};
            if (SUCCEEDED(g_vdm->GetWindowDesktopId(hwnd, &desktopId))) {
                int index = DesktopIndexOf(list, desktopId);
                if (index >= 0) best = std::min(best, index);
            }
        }
        if (best != INT_MAX) return best;

        for (HWND hwnd : windows) {
            if (!hwnd) continue;
            BOOL onCurrent = FALSE;
            if (SUCCEEDED(
                    g_vdm->IsWindowOnCurrentVirtualDesktop(hwnd, &onCurrent)) &&
                onCurrent) {
                return CurrentGroupKey(list);
            }
        }
    }

    // Windows exist but their desktop couldn't be determined: keep the
    // button in the current desktop group when we know a current desktop,
    // otherwise in the native-order tail.
    if (!windows.empty() && (list.hasCurrent || !list.ids.empty())) {
        return CurrentGroupKey(list);
    }
    return kTailGroupKey;
}

// ---------------------------------------------------------------------------
// Taskbar host discovery and XAML helpers (adapted from Taskbar Split, GPL-3.0)
// ---------------------------------------------------------------------------

FrameworkElement FindDirectChild(
    FrameworkElement const& parent,
    std::function<bool(FrameworkElement const&)> const& predicate) {
    if (!parent) return nullptr;
    int count = media::VisualTreeHelper::GetChildrenCount(parent);
    for (int index = 0; index < count; ++index) {
        auto child = media::VisualTreeHelper::GetChild(parent, index)
                         .try_as<FrameworkElement>();
        if (child && predicate(child)) return child;
    }
    return nullptr;
}

FrameworkElement FindDirectChildByName(FrameworkElement const& parent,
                                       wchar_t const* name) {
    return FindDirectChild(parent, [name](FrameworkElement const& child) {
        return child.Name() == name;
    });
}

FrameworkElement FindDirectChildByClass(FrameworkElement const& parent,
                                        wchar_t const* className) {
    return FindDirectChild(parent, [className](FrameworkElement const& child) {
        return winrt::get_class_name(child) == className;
    });
}

FrameworkElement FindChildByName(FrameworkElement const& parent,
                                 std::wstring_view name, int depth = 0) {
    if (!parent || depth > 5) return nullptr;
    int count = media::VisualTreeHelper::GetChildrenCount(parent);
    for (int i = 0; i < count; ++i) {
        auto child = media::VisualTreeHelper::GetChild(parent, i)
                         .try_as<FrameworkElement>();
        if (!child) continue;
        if (child.Name() == name) return child;
        if (auto result = FindChildByName(child, name, depth + 1)) return result;
    }
    return nullptr;
}

std::vector<FrameworkElement> RepeaterElements(FrameworkElement const& value) {
    std::vector<FrameworkElement> elements;
    auto repeater =
        value.try_as<winrt::Microsoft::UI::Xaml::Controls::ItemsRepeater>();
    if (!repeater) return elements;
    auto source = repeater.ItemsSourceView();
    int count = source ? source.Count() : 0;
    elements.reserve(count);
    for (int index = 0; index < count; ++index) {
        auto item = repeater.TryGetElement(index);
        auto element = item ? item.try_as<FrameworkElement>() : nullptr;
        if (element) elements.push_back(element);
    }
    return elements;
}

void* CTaskBand_ITaskListWndSite_vftable = nullptr;
using CTaskBand_GetTaskbarHost_t = void*(WINAPI*)(void*, void**);
CTaskBand_GetTaskbarHost_t CTaskBand_GetTaskbarHost_Original = nullptr;
void* TaskbarHost_FrameHeight_Original = nullptr;
using RefCount_Decref_t = void(WINAPI*)(void*);
RefCount_Decref_t RefCount_Decref_Original = nullptr;

struct SharedPtrGuard {
    void* controlBlock;
    ~SharedPtrGuard() {
        if (controlBlock && RefCount_Decref_Original) {
            RefCount_Decref_Original(controlBlock);
        }
    }
};

XamlRoot TaskbarXamlRoot(HWND taskbarWindow) {
    HWND taskbandWindow = reinterpret_cast<HWND>(
        GetPropW(taskbarWindow, L"TaskbandHWND"));
    if (!taskbandWindow) return nullptr;

    auto taskBand = reinterpret_cast<void*>(GetWindowLongPtrW(taskbandWindow, 0));
    if (!taskBand) return nullptr;

    void* site = taskBand;
    bool found = false;
    for (int slot = 0; slot < 20; ++slot) {
        if (*reinterpret_cast<void**>(site) ==
            CTaskBand_ITaskListWndSite_vftable) {
            found = true;
            break;
        }
        site = reinterpret_cast<void**>(site) + 1;
    }
    if (!found) return nullptr;

    void* hostSharedPtr[2]{};
    CTaskBand_GetTaskbarHost_Original(site, hostSharedPtr);
    SharedPtrGuard release{hostSharedPtr[1]};
    if (!hostSharedPtr[0]) return nullptr;

    size_t elementOffset = 0;
#if defined(_M_X64) || defined(__x86_64__)
    auto bytes = reinterpret_cast<BYTE const*>(TaskbarHost_FrameHeight_Original);
    if (bytes[0] == 0x48 && bytes[1] == 0x83 && bytes[2] == 0xEC &&
        bytes[4] == 0x48 && bytes[5] == 0x83 && bytes[6] == 0xC1 &&
        bytes[7] <= 0x7F) {
        elementOffset = bytes[7];
    } else {
        Wh_Log(L"Unsupported TaskbarHost::FrameHeight implementation");
        return nullptr;
    }
#else
    return nullptr;
#endif

    auto unknown = *reinterpret_cast<IUnknown**>(
        reinterpret_cast<BYTE*>(hostSharedPtr[0]) + elementOffset);
    if (!unknown) return nullptr;

    FrameworkElement hostedElement{nullptr};
    unknown->QueryInterface(winrt::guid_of<FrameworkElement>(),
                            winrt::put_abi(hostedElement));
    return hostedElement ? hostedElement.XamlRoot() : nullptr;
}

FrameworkElement FindTaskbarRepeater(FrameworkElement const& root) {
    auto frame = FindDirectChildByClass(root, L"Taskbar.TaskbarFrame");
    auto grid = frame ? FindDirectChildByName(frame, L"RootGrid") : nullptr;
    return grid ? FindDirectChildByName(grid, L"TaskbarFrameRepeater")
                : nullptr;
}

winrt::weak_ref<FrameworkElement> g_repeaterCache;
std::atomic<bool> g_repeaterCacheInvalidated{false};

FrameworkElement GetTaskbarRepeater() {
    if (g_repeaterCacheInvalidated.exchange(false)) {
        g_repeaterCache = nullptr;
    }
    if (auto cached = g_repeaterCache.get()) {
        if (cached.XamlRoot()) return cached;
        g_repeaterCache = nullptr;
    }

    HWND window = g_taskbarWindow;
    auto root = window ? TaskbarXamlRoot(window) : nullptr;
    auto content = root ? root.Content().try_as<FrameworkElement>() : nullptr;
    auto repeater = content ? FindTaskbarRepeater(content) : nullptr;
    if (repeater) g_repeaterCache = repeater;
    return repeater;
}

double ElementWidth(FrameworkElement const& element) {
    if (element.Visibility() != Visibility::Visible) return 0;
    Thickness margin = element.Margin();
    double width = element.ActualWidth();
    if (width <= 0) {
        width = std::max(0.0, static_cast<double>(element.DesiredSize().Width));
    }
    return std::max(0.0, margin.Left + width + margin.Right);
}

// Content DesiredSize avoids the inflated ActualWidth caused by the shell's
// negative-margin collapse (adapted from Taskbar Split / m417z).
double SystemButtonWidth(FrameworkElement const& element) {
    if (element.Visibility() != Visibility::Visible) return 0;
    double width = element.ActualWidth();
    if (media::VisualTreeHelper::GetChildrenCount(element) > 0) {
        auto child = media::VisualTreeHelper::GetChild(element, 0)
                         .try_as<FrameworkElement>();
        if (child) width = child.DesiredSize().Width;
    }
    auto margin = element.Margin();
    return std::max(0.0, width + margin.Left + margin.Right);
}

double ElementX(FrameworkElement const& element,
                FrameworkElement const& relativeTo) {
    return element.TransformToVisual(relativeTo)
        .TransformPoint(winrt::Windows::Foundation::Point{0, 0})
        .X;
}

enum class SystemButtonKind { None, Start, Widgets, Search, TaskView };

SystemButtonKind GetSystemButtonKind(FrameworkElement const& element) {
    auto className = winrt::get_class_name(element);
    if (className == L"Taskbar.ExperienceToggleButton") {
        auto id = Automation::AutomationProperties::GetAutomationId(element);
        if (id == L"StartButton") return SystemButtonKind::Start;
        if (id == L"TaskViewButton") return SystemButtonKind::TaskView;
    } else if (className == L"Taskbar.AugmentedEntryPointButton" &&
               element.Name() == L"AugmentedEntryPointButton") {
        return SystemButtonKind::Widgets;
    } else if (className == L"Taskbar.TaskbarExtensionElement") {
        return SystemButtonKind::Search;
    }
    return SystemButtonKind::None;
}

winrt::weak_ref<FrameworkElement> g_widgetsCache;
winrt::weak_ref<FrameworkElement> g_widgetsFrame;
ULONGLONG g_widgetsNextSearch = 0;
std::atomic<bool> g_widgetsInvalidated{true};

FrameworkElement FindWidgets(FrameworkElement const& node, int depth = 0) {
    if (!node || depth > 16) return nullptr;
    if (GetSystemButtonKind(node) == SystemButtonKind::Widgets) return node;
    int count = media::VisualTreeHelper::GetChildrenCount(node);
    for (int i = 0; i < count; ++i) {
        auto child =
            media::VisualTreeHelper::GetChild(node, i).try_as<FrameworkElement>();
        if (auto found = FindWidgets(child, depth + 1)) return found;
    }
    return nullptr;
}

void ReserveNativeWidgets(FrameworkElement const& content, double& leftEdge,
                          double& rightEdge) {
    auto frame = FindDirectChildByClass(content, L"Taskbar.TaskbarFrame");
    if (!frame) return;
    if (g_widgetsInvalidated.exchange(false) || g_widgetsFrame.get() != frame) {
        g_widgetsCache = nullptr;
        g_widgetsFrame = frame;
        g_widgetsNextSearch = 0;
    }
    auto widget = g_widgetsCache.get();
    if (widget) {
        auto parent = widget.as<DependencyObject>();
        bool attached = false;
        bool visible = true;
        for (int depth = 0; parent && depth <= 16; ++depth) {
            if (auto ancestor = parent.try_as<FrameworkElement>()) {
                if (ancestor.Visibility() != Visibility::Visible) {
                    visible = false;
                }
            }
            if (parent == frame) {
                attached = true;
                break;
            }
            parent = media::VisualTreeHelper::GetParent(parent);
        }
        if (!attached) {
            widget = nullptr;
            g_widgetsCache = nullptr;
            g_widgetsNextSearch = 0;
        } else if (!visible) {
            return;
        }
    }
    if (!widget) {
        auto now = GetTickCount64();
        if (now < g_widgetsNextSearch) return;
        g_widgetsNextSearch = now + 1000;
        widget = FindWidgets(frame);
        g_widgetsCache = widget;
    }
    if (!widget || widget.Visibility() != Visibility::Visible) return;
    double width = SystemButtonWidth(widget);
    if (width <= 0) return;
    double x = ElementX(widget, content);
    if (x + width / 2 >= content.ActualWidth() / 2) {
        rightEdge = std::min(rightEdge, x);
    } else {
        leftEdge = std::max(leftEdge, x + width);
    }
}

bool IsTaskButton(FrameworkElement const& element) {
    return winrt::get_class_name(element) == L"Taskbar.TaskListButton";
}

// ---------------------------------------------------------------------------
// TaskListButton symbols, view model bridge, pinned/window resolution
// (adapted from Taskbar App State Indicators, GPL-3.0)
// ---------------------------------------------------------------------------

using TaskListButton_GetIsRunning_t = HRESULT(WINAPI*)(void*, bool*);
TaskListButton_GetIsRunning_t TaskListButton_GetIsRunning_Original = nullptr;

bool ButtonIsRunning(FrameworkElement const& element) {
    if (!TaskListButton_GetIsRunning_Original) return true;
    bool running = false;
    HRESULT result = TaskListButton_GetIsRunning_Original(
        winrt::get_abi(element.as<winrt::Windows::Foundation::IUnknown>()),
        &running);
    return SUCCEEDED(result) ? running : true;
}

// {b081d9d6-9b45-5363-8a4d-854add6abe7e}
constexpr winrt::guid IID_ITaskItemCompat{
    0xb081d9d6, 0x9b45, 0x5363, {0x8a, 0x4d, 0x85, 0x4a, 0xdd, 0x6a, 0xbe, 0x7e}};
// {a152e779-93df-5be2-af2c-d342452b0ce0}
constexpr winrt::guid IID_ITaskGroupCompat{
    0xa152e779, 0x93df, 0x5be2, {0xaf, 0x2c, 0xd3, 0x42, 0x45, 0x2b, 0x0c, 0xe0}};

struct ITaskItemCompat : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_AppId(void** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_UniqueId() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_WindowId(HWND* value) = 0;
};

struct ITaskGroupCompat : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_AppId(void** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_UniqueId() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_DisplayName() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AccessibleName() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Icon() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_OverlayIcon() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_OverlayIconDescription() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Badge() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsRequestingAttention() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Progress() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_VisualState() = 0;
    virtual HRESULT STDMETHODCALLTYPE put_VisualState() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Bounds() = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Bounds() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Items(void** value) = 0;
};

void* TaskListWindowViewModel_ITaskListWindowViewModel_vftable = nullptr;
void* TaskListWindowViewModel_ITaskbarAppItemViewModel_vftable = nullptr;
void* TaskListGroupViewModel_ITaskbarAppItemViewModel_vftable = nullptr;
void* TaskListGroupViewModel_ITaskListGroupViewModel_vftable = nullptr;

using ITaskListWindowViewModel_get_TaskItem_t = HRESULT(WINAPI*)(void*, void**);
ITaskListWindowViewModel_get_TaskItem_t ITaskListWindowViewModel_get_TaskItem = nullptr;

using TaskListGroupViewModel_get_TaskGroup_t = HRESULT(WINAPI*)(void*, void**);
TaskListGroupViewModel_get_TaskGroup_t TaskListGroupViewModel_get_TaskGroup = nullptr;

using ViewModel_get_IsPinned_t = HRESULT(WINAPI*)(void*, bool*);
ViewModel_get_IsPinned_t TaskListWindowViewModel_AppItem_get_IsPinned = nullptr;
ViewModel_get_IsPinned_t TaskListWindowViewModel_Window_get_IsPinned = nullptr;
ViewModel_get_IsPinned_t TaskListGroupViewModel_AppItem_get_IsPinned = nullptr;
ViewModel_get_IsPinned_t TaskListGroupViewModel_Group_get_IsPinned = nullptr;

bool IsPinnedStateAvailable() {
    return TaskListWindowViewModel_AppItem_get_IsPinned ||
           TaskListWindowViewModel_Window_get_IsPinned ||
           TaskListGroupViewModel_AppItem_get_IsPinned ||
           TaskListGroupViewModel_Group_get_IsPinned;
}

bool IsViewModelBridgeAvailable() {
    return TaskListWindowViewModel_ITaskListWindowViewModel_vftable &&
           ITaskListWindowViewModel_get_TaskItem &&
           TaskListGroupViewModel_ITaskbarAppItemViewModel_vftable &&
           TaskListGroupViewModel_get_TaskGroup;
}

HWND GetTaskItemWindow(::IUnknown* taskItemUnknown) {
    winrt::com_ptr<ITaskItemCompat> taskItem;
    if (FAILED(taskItemUnknown->QueryInterface(IID_ITaskItemCompat,
                                               taskItem.put_void()))) {
        return nullptr;
    }
    HWND hWnd = nullptr;
    if (FAILED(taskItem->get_WindowId(&hWnd)) || !hWnd) return nullptr;
    if (HWND root = GetAncestor(hWnd, GA_ROOT)) hWnd = root;
    return hWnd;
}

bool SafeReadPointer(const void* address, void** value) {
    SIZE_T read = 0;
    return ReadProcessMemory(GetCurrentProcess(), address, value,
                             sizeof(*value), &read) &&
           read == sizeof(*value);
}

enum class ViewModelKind { kNone, kWindow, kGroup };

ViewModelKind GetViewModelKind(void* object) {
    auto slots = static_cast<void**>(object);
    for (int i = 0; i < 12; i++) {
        void* vftable = nullptr;
        if (!SafeReadPointer(&slots[i], &vftable)) break;
        if (!vftable) continue;
        if (vftable == TaskListWindowViewModel_ITaskListWindowViewModel_vftable ||
            vftable == TaskListWindowViewModel_ITaskbarAppItemViewModel_vftable) {
            return ViewModelKind::kWindow;
        }
        if (vftable == TaskListGroupViewModel_ITaskbarAppItemViewModel_vftable ||
            vftable == TaskListGroupViewModel_ITaskListGroupViewModel_vftable) {
            return ViewModelKind::kGroup;
        }
    }
    return ViewModelKind::kNone;
}

void* FindInterfaceByVtable(void* object, void* vftable) {
    if (!object || !vftable) return nullptr;
    auto slots = static_cast<void**>(object);
    for (int distance = 0; distance <= 16; distance++) {
        for (int i : {distance, -distance}) {
            void* value = nullptr;
            if (SafeReadPointer(&slots[i], &value) && value == vftable) {
                return &slots[i];
            }
        }
    }
    return nullptr;
}

int GetRepeaterItemIndex(
    const winrt::Microsoft::UI::Xaml::Controls::ItemsRepeater& repeater,
    FrameworkElement const& button, int count) {
    int index = repeater.GetElementIndex(button);
    if (index >= 0) return index < count ? index : -1;
    void* buttonIdentity =
        winrt::get_abi(button.as<winrt::Windows::Foundation::IUnknown>());
    for (int i = 0; i < count; i++) {
        auto element = repeater.TryGetElement(i);
        if (element &&
            winrt::get_abi(element.as<winrt::Windows::Foundation::IUnknown>()) ==
                buttonIdentity) {
            return i;
        }
    }
    return -1;
}

winrt::Windows::Foundation::IInspectable GetButtonItem(
    FrameworkElement const& button) {
    try {
        auto parent = media::VisualTreeHelper::GetParent(button);
        auto repeater = parent
                            ? parent.try_as<
                                  winrt::Microsoft::UI::Xaml::Controls::ItemsRepeater>()
                            : nullptr;
        if (!repeater) return nullptr;
        auto view = repeater.ItemsSourceView();
        int count = view ? view.Count() : 0;
        int index = GetRepeaterItemIndex(repeater, button, count);
        return index >= 0 ? view.GetAt(index) : nullptr;
    } catch (...) {
        return nullptr;
    }
}

int ReadPinnedFromItem(winrt::Windows::Foundation::IInspectable const& item) {
    if (!item || !IsPinnedStateAvailable()) return -1;
    try {
        void* raw = winrt::get_abi(item);
        struct Candidate {
            void* vftable;
            ViewModel_get_IsPinned_t get;
        };
        Candidate candidates[2] = {};
        switch (GetViewModelKind(raw)) {
            case ViewModelKind::kWindow:
                candidates[0] = {TaskListWindowViewModel_ITaskbarAppItemViewModel_vftable,
                                 TaskListWindowViewModel_AppItem_get_IsPinned};
                candidates[1] = {TaskListWindowViewModel_ITaskListWindowViewModel_vftable,
                                 TaskListWindowViewModel_Window_get_IsPinned};
                break;
            case ViewModelKind::kGroup:
                candidates[0] = {TaskListGroupViewModel_ITaskbarAppItemViewModel_vftable,
                                 TaskListGroupViewModel_AppItem_get_IsPinned};
                candidates[1] = {TaskListGroupViewModel_ITaskListGroupViewModel_vftable,
                                 TaskListGroupViewModel_Group_get_IsPinned};
                break;
            default:
                return -1;
        }
        for (auto const& c : candidates) {
            if (!c.vftable || !c.get) continue;
            void* iface = FindInterfaceByVtable(raw, c.vftable);
            if (!iface) continue;
            bool value = false;
            if (SUCCEEDED(c.get(iface, &value))) return value ? 1 : 0;
        }
    } catch (...) {
    }
    return -1;
}

bool ResolveButtonWindows(winrt::Windows::Foundation::IInspectable const& item,
                          ViewModelKind kind, std::vector<HWND>& windows) {
    windows.clear();
    if (!item) return false;

    if (kind == ViewModelKind::kWindow) {
        if (!IsViewModelBridgeAvailable()) return false;
        void* windowViewModel = FindInterfaceByVtable(
            winrt::get_abi(item),
            TaskListWindowViewModel_ITaskListWindowViewModel_vftable);
        if (!windowViewModel) return false;
        winrt::com_ptr<::IUnknown> taskItem;
        if (SUCCEEDED(ITaskListWindowViewModel_get_TaskItem(
                windowViewModel, taskItem.put_void())) &&
            taskItem) {
            if (HWND hWnd = GetTaskItemWindow(taskItem.get())) {
                windows.push_back(hWnd);
            }
        }
        return true;
    }

    if (kind == ViewModelKind::kGroup) {
        if (!IsViewModelBridgeAvailable()) return false;
        void* groupViewModel = FindInterfaceByVtable(
            winrt::get_abi(item),
            TaskListGroupViewModel_ITaskbarAppItemViewModel_vftable);
        if (!groupViewModel) return false;
        winrt::com_ptr<::IUnknown> taskGroupUnknown;
        if (FAILED(TaskListGroupViewModel_get_TaskGroup(
                groupViewModel, taskGroupUnknown.put_void())) ||
            !taskGroupUnknown) {
            return false;
        }
        winrt::com_ptr<ITaskGroupCompat> taskGroup;
        if (FAILED(taskGroupUnknown->QueryInterface(
                IID_ITaskGroupCompat, taskGroup.put_void()))) {
            return false;
        }
        winrt::Windows::Foundation::Collections::IVectorView<
            winrt::Windows::Foundation::IInspectable>
            items;
        if (SUCCEEDED(taskGroup->get_Items(winrt::put_abi(items))) && items) {
            uint32_t count = items.Size();
            for (uint32_t i = 0; i < count; i++) {
                auto taskItem = items.GetAt(i);
                if (HWND hWnd = GetTaskItemWindow(
                        static_cast<::IUnknown*>(winrt::get_abi(taskItem)))) {
                    windows.push_back(hWnd);
                }
            }
        }
        return true;
    }

    return false;
}

// ---------------------------------------------------------------------------
// Native pinned-button visuals suppression
// ---------------------------------------------------------------------------

// Composition opacity is used instead of the XAML Opacity property so the
// template's own visual states cannot re-show the element on hover/active.
void SetElementVisualOpacity(FrameworkElement const& element, float opacity) {
    try {
        auto visual = Hosting::ElementCompositionPreview::GetElementVisual(element);
        visual.StopAnimation(L"Opacity");
        visual.Opacity(opacity);
    } catch (...) {
    }
}

struct SuppressedButton {
    winrt::weak_ref<FrameworkElement> button;
    std::vector<winrt::weak_ref<FrameworkElement>> parts;
    std::vector<void*> partAbis;
};

std::unordered_map<void*, SuppressedButton> g_suppressed;

void RestoreSuppressedButton(SuppressedButton& entry) {
    for (auto const& part : entry.parts) {
        if (auto element = part.get()) {
            SetElementVisualOpacity(element, 1.0f);
        }
    }
    entry.parts.clear();
    entry.partAbis.clear();
}

void RestoreAllSuppressed() {
    for (auto& [key, entry] : g_suppressed) {
        RestoreSuppressedButton(entry);
    }
    g_suppressed.clear();
}

void SuppressButtonIndicators(FrameworkElement const& button) {
    void* key = winrt::get_abi(button);
    auto iconPanel = FindChildByName(button, L"IconPanel");
    if (!iconPanel) iconPanel = button;

    auto& entry = g_suppressed[key];
    if (!entry.button.get()) entry.button = button;

    static constexpr wchar_t kNames[][24] = {
        L"RunningIndicator", L"ProgressIndicator", L"MultiWindowElement",
        L"BackgroundElement"};

    for (auto const& name : kNames) {
        auto found = FindChildByName(iconPanel, name);
        if (!found && iconPanel != button) found = FindChildByName(button, name);
        if (!found) continue;

        void* abi = winrt::get_abi(found);
        bool tracked = std::find(entry.partAbis.begin(), entry.partAbis.end(),
                                 abi) != entry.partAbis.end();
        if (!tracked) {
            entry.partAbis.push_back(abi);
            entry.parts.push_back(found);
        }
        SetElementVisualOpacity(found, 0.0f);
    }
}

void ApplyPinnedStyle(FrameworkElement const& button, bool suppress) {
    if (!button) return;
    void* key = winrt::get_abi(button);
    if (suppress) {
        SuppressButtonIndicators(button);
    } else {
        auto it = g_suppressed.find(key);
        if (it != g_suppressed.end()) {
            RestoreSuppressedButton(it->second);
            g_suppressed.erase(it);
        }
    }
}

// ---------------------------------------------------------------------------
// Separator overlay (only used for groupSeparator = line)
// ---------------------------------------------------------------------------

struct SeparatorOverlay {
    FrameworkElement host{nullptr};
    Controls::Canvas canvas{nullptr};
    std::vector<Shapes::Rectangle> pool;

    void Cleanup() {
        if (canvas) {
            try {
                if (auto hostElement = host) {
                    if (auto panel = hostElement.try_as<Controls::Panel>()) {
                        auto children = panel.Children();
                        uint32_t count = children.Size();
                        void* canvasAbi =
                            winrt::get_abi(canvas.as<winrt::Windows::Foundation::IUnknown>());
                        for (uint32_t i = 0; i < count; ++i) {
                            auto child = children.GetAt(i);
                            if (child &&
                                winrt::get_abi(child.as<
                                    winrt::Windows::Foundation::IUnknown>()) ==
                                    canvasAbi) {
                                children.RemoveAt(i);
                                break;
                            }
                        }
                    }
                }
            } catch (...) {
            }
        }
        canvas = nullptr;
        host = nullptr;
        pool.clear();
    }

    bool Ensure(FrameworkElement const& content) {
        if (canvas && host == content) return true;
        Cleanup();
        if (!content) return false;
        auto panel = content.try_as<Controls::Panel>();
        if (!panel) return false;
        try {
            Controls::Canvas newCanvas;
            newCanvas.IsHitTestVisible(false);
            newCanvas.HorizontalAlignment(HorizontalAlignment::Stretch);
            newCanvas.VerticalAlignment(VerticalAlignment::Stretch);
            try {
                Controls::Grid::SetColumnSpan(newCanvas, 16);
            } catch (...) {
            }
            panel.Children().Append(newCanvas);
            canvas = newCanvas;
            host = content;
            return true;
        } catch (...) {
            canvas = nullptr;
            host = nullptr;
            return false;
        }
    }

    void Update(FrameworkElement const& content,
                std::vector<double> const& positions) {
        if (!Ensure(content)) return;
        try {
            while (pool.size() < positions.size()) {
                Shapes::Rectangle rect;
                rect.Width(1.0);
                rect.Height(16.0);
                rect.Fill(media::SolidColorBrush(
                    winrt::Windows::UI::ColorHelper::FromArgb(72, 150, 150, 150)));
                rect.IsHitTestVisible(false);
                canvas.Children().Append(rect);
                pool.push_back(rect);
            }
            double height = content.ActualHeight();
            double top = std::max(0.0, (height - 16.0) / 2.0);
            for (size_t i = 0; i < pool.size(); ++i) {
                auto& rect = pool[i];
                if (i < positions.size()) {
                    Controls::Canvas::SetLeft(rect, positions[i] - 0.5);
                    Controls::Canvas::SetTop(rect, top);
                    rect.Visibility(Visibility::Visible);
                } else {
                    rect.Visibility(Visibility::Collapsed);
                }
            }
        } catch (...) {
        }
    }

    void HideAll() {
        for (auto& rect : pool) {
            try {
                rect.Visibility(Visibility::Collapsed);
            } catch (...) {
            }
        }
    }
};

SeparatorOverlay g_separators;

// ---------------------------------------------------------------------------
// Layout planning
// ---------------------------------------------------------------------------

struct ButtonInfo {
    FrameworkElement element;
    double width = 0;
    bool running = false;
    int pinned = -1;  // 1 pinned, 0 not pinned, -1 unknown
    int desktopGroup = kTailGroupKey;
    bool overflow = false;
};

struct ButtonInfoCacheEntry {
    int generation = -1;
    void* itemAbi = nullptr;
    int pinned = -1;
    int desktopGroup = kTailGroupKey;
};

// Incremented on every refresh/timer change so cached desktop lookups are
// recomputed on the next layout pass.
int g_cacheGeneration = 1;
std::unordered_map<void*, ButtonInfoCacheEntry> g_buttonInfoCache;
DesktopList g_desktopList;
int g_desktopListGeneration = -1;

const DesktopList& GetDesktopList() {
    if (g_desktopListGeneration != g_cacheGeneration) {
        g_desktopList = ReadDesktopList();
        g_desktopListGeneration = g_cacheGeneration;
    }
    return g_desktopList;
}

void InvalidateCache() {
    g_cacheGeneration++;
    g_buttonInfoCache.clear();
}

struct ResolvedButton {
    int pinned = -1;
    int desktopGroup = kTailGroupKey;
    void* itemAbi = nullptr;
};

ResolvedButton ResolveButton(FrameworkElement const& button, bool useCache) {
    ResolvedButton result;
    void* key = winrt::get_abi(button);

    winrt::Windows::Foundation::IInspectable item = GetButtonItem(button);
    void* itemAbi = item
                        ? winrt::get_abi(item.as<winrt::Windows::Foundation::IUnknown>())
                        : nullptr;

    if (useCache && itemAbi) {
        auto it = g_buttonInfoCache.find(key);
        if (it != g_buttonInfoCache.end() &&
            it->second.generation == g_cacheGeneration &&
            it->second.itemAbi == itemAbi) {
            result.pinned = it->second.pinned;
            result.desktopGroup = it->second.desktopGroup;
            result.itemAbi = itemAbi;
            return result;
        }
    }

    ViewModelKind kind = item ? GetViewModelKind(winrt::get_abi(item))
                              : ViewModelKind::kNone;
    result.itemAbi = itemAbi;
    result.pinned = ReadPinnedFromItem(item);

    if (result.pinned != 1 && IsViewModelBridgeAvailable() &&
        kind != ViewModelKind::kNone) {
        std::vector<HWND> windows;
        // Only running buttons need desktop grouping; pinned apps stay in
        // the pinned section regardless of their windows' desktops.
        if (ResolveButtonWindows(item, kind, windows) && !windows.empty()) {
            result.desktopGroup =
                DesktopGroupForWindows(windows, GetDesktopList());
        }
    }

    if (useCache && itemAbi) {
        g_buttonInfoCache[key] = ButtonInfoCacheEntry{
            g_cacheGeneration, itemAbi, result.pinned, result.desktopGroup};
    }
    return result;
}

bool TaskbarLayoutSupported(FrameworkElement const& content,
                            FrameworkElement const& repeater,
                            std::vector<FrameworkElement> const& systemButtons) {
    HWND window = g_taskbarWindow;
    if (!window) return false;
    RECT rect{};
    if (!GetWindowRect(window, &rect)) return false;
    if (rect.bottom - rect.top >= rect.right - rect.left) return false;

    // Only left-aligned Start is supported; leave centered/right layouts
    // untouched (native layout stays in effect).
    for (auto const& button : systemButtons) {
        if (GetSystemButtonKind(button) == SystemButtonKind::Start) {
            double x = ElementX(button, content);
            if (x > 120.0) return false;
            break;
        }
    }
    (void)repeater;
    return true;
}

struct PlanResult {
    bool ready = false;
    std::vector<std::tuple<FrameworkElement, bool>> pinnedStyles;
    std::vector<double> separatorPositions;
};

struct Placement {
    winrt::weak_ref<FrameworkElement> element;
    float x;
};

thread_local std::unordered_map<void*, Placement> g_arrangePlan;
thread_local bool g_useArrangePlan = false;
thread_local bool g_insideArrange = false;
thread_local PlanResult g_planResult;

void PlanElement(FrameworkElement const& element, double x) {
    g_arrangePlan.emplace(
        winrt::get_abi(element),
        Placement{element, static_cast<float>(x)});
}

bool BuildLayoutPlan() {
    g_arrangePlan.clear();
    g_planResult = {};
    try {
        auto repeater = GetTaskbarRepeater();
        auto content = repeater && repeater.XamlRoot()
                           ? repeater.XamlRoot().Content().try_as<FrameworkElement>()
                           : nullptr;
        if (!repeater || !content) return false;
        double repeaterX = ElementX(repeater, content);

        auto children = RepeaterElements(repeater);
        std::vector<ButtonInfo> taskButtons;
        std::vector<FrameworkElement> systemButtons;
        FrameworkElement overflowElement{nullptr};
        taskButtons.reserve(children.size());

        for (auto const& child : children) {
            if (child.Visibility() != Visibility::Visible) continue;
            if (IsTaskButton(child) && ElementWidth(child) > 0) {
                taskButtons.push_back({child, ElementWidth(child), false});
            } else if (GetSystemButtonKind(child) != SystemButtonKind::None) {
                // Widgets are left at their native position and reserved by
                // ReserveNativeWidgets instead of being moved left.
                if (GetSystemButtonKind(child) != SystemButtonKind::Widgets) {
                    systemButtons.push_back(child);
                }
            } else if (winrt::get_class_name(child) ==
                           L"Taskbar.OverflowToggleButton" ||
                       child.Name() == L"OverflowButton") {
                overflowElement = child;
            }
        }

        if (!TaskbarLayoutSupported(content, repeater, systemButtons)) {
            return false;
        }

        auto rank = [](FrameworkElement const& element) {
            switch (GetSystemButtonKind(element)) {
                case SystemButtonKind::Start: return 0;
                case SystemButtonKind::Search: return 1;
                case SystemButtonKind::TaskView: return 2;
                default: return 3;
            }
        };
        std::stable_sort(systemButtons.begin(), systemButtons.end(),
                         [&](auto const& a, auto const& b) {
                             return rank(a) < rank(b);
                         });

        double leftEdge = 0.0;
        for (auto const& button : systemButtons) {
            double width = SystemButtonWidth(button);
            if (width > 0) {
                PlanElement(button, leftEdge - repeaterX);
                leftEdge += width;
            }
        }

        auto tray = FindDirectChildByClass(content, L"SystemTray.SystemTrayFrame");
        double rightEdge = tray ? ElementX(tray, content)
                                : static_cast<double>(content.ActualWidth());
        ReserveNativeWidgets(content, leftEdge, rightEdge);
        rightEdge -= 8.0;  // tray gap
        if (rightEdge <= leftEdge) return false;

        for (auto& button : taskButtons) {
            button.running = ButtonIsRunning(button.element);
            auto resolved = ResolveButton(button.element, true);
            button.pinned = resolved.pinned;
            button.desktopGroup = resolved.desktopGroup;
        }

        std::vector<ButtonInfo*> pinnedButtons;
        std::vector<ButtonInfo*> runningButtons;
        for (auto& button : taskButtons) {
            // Pinned apps (running or not) stay in the pinned zone. Running
            // unpinned apps go to the middle zone. Unknown pinned state falls
            // back to running state.
            bool isPinned = button.pinned == 1;
            if (button.pinned < 0) isPinned = !button.running;
            (isPinned ? pinnedButtons : runningButtons).push_back(&button);
        }

        if (overflowElement) {
            overflowElement.UpdateLayout();
            double width = ElementWidth(overflowElement);
            if (width > 0) {
                taskButtons.push_back({overflowElement, width, true, 0,
                                       kTailGroupKey, true});
                runningButtons.push_back(&taskButtons.back());
            }
        }

        double pinnedStart = leftEdge;
        double pinnedWidth = 0.0;
        bool pinnedVisible = !g_settings.pinnedHidden.load();
        if (pinnedVisible) {
            for (auto* button : pinnedButtons) pinnedWidth += button->width;
        }
        double span = std::max(0.0, rightEdge - pinnedStart);
        double pinnedStep = 1.0;
        if (pinnedWidth > span && pinnedWidth > 0) {
            pinnedStep = span / pinnedWidth;
        }

        // Pinned zone: original Windows pinned order, native widths (or
        // evenly overlapped only when the pinned section alone is too wide).
        for (auto* button : pinnedButtons) {
            g_planResult.pinnedStyles.emplace_back(button->element,
                                                   pinnedVisible);
        }
        if (pinnedVisible) {
            double x = pinnedStart;
            for (auto* button : pinnedButtons) {
                PlanElement(button->element, x - repeaterX);
                x += button->width * pinnedStep;
            }
        } else {
            for (auto* button : pinnedButtons) {
                // Moving the rect off-screen hides the pinned section without
                // mutating Visibility/ItemsRepeater layout or Windows' pins.
                PlanElement(button->element, -10000.0 - repeaterX);
            }
        }

        // Running zone grouped by virtual desktop index.
        std::map<int, std::vector<ButtonInfo*>> groupsByKey;
        for (auto* button : runningButtons) {
            groupsByKey[button->desktopGroup].push_back(button);
        }

        const auto& desktopList = GetDesktopList();
        std::map<int, std::vector<ButtonInfo*>> orderedGroups;
        if (g_settings.showEmptyDesktops.load() && !desktopList.ids.empty()) {
            for (size_t i = 0; i < desktopList.ids.size(); ++i) {
                orderedGroups[static_cast<int>(i)];
            }
        }
        for (auto& [key, buttons] : groupsByKey) {
            orderedGroups[key] = std::move(buttons);
        }

        constexpr double kEmptyDesktopSlotWidth = 12.0;
        const double baseGap = g_settings.separatorLine.load() ? 12.0 : 8.0;
        double groupsWidth = 0.0;
        for (auto& [key, buttons] : orderedGroups) {
            if (buttons.empty()) {
                groupsWidth += kEmptyDesktopSlotWidth;
            } else {
                for (auto* button : buttons) groupsWidth += button->width;
            }
        }
        double gapsWidth = orderedGroups.size() > 1
                               ? baseGap * (orderedGroups.size() - 1)
                               : 0.0;
        double runningWidth = groupsWidth + gapsWidth;

        double pinnedEnd =
            pinnedVisible ? pinnedStart + pinnedWidth * pinnedStep : pinnedStart;
        double freeSpan = std::max(0.0, rightEdge - pinnedEnd);
        double runningStart = pinnedEnd;
        double step = 1.0;
        if (runningWidth > 0) {
            if (runningWidth <= freeSpan) {
                runningStart = pinnedEnd + (freeSpan - runningWidth) / 2.0;
            } else if (freeSpan > 0) {
                step = freeSpan / runningWidth;
            } else {
                step = 0.0;
            }
        }

        double x = runningStart;
        bool firstGroup = true;
        for (auto& [key, buttons] : orderedGroups) {
            if (!firstGroup) {
                double gapCenter = x - (baseGap * step) / 2.0;
                if (g_settings.separatorLine.load()) {
                    g_planResult.separatorPositions.push_back(gapCenter);
                }
                x += baseGap * step;
            }
            firstGroup = false;
            if (buttons.empty()) {
                x += kEmptyDesktopSlotWidth * step;
                continue;
            }
            for (auto* button : buttons) {
                PlanElement(button->element, x - repeaterX);
                x += button->width * step;
            }
        }

        g_planResult.ready = true;
        return true;
    } catch (...) {
        g_arrangePlan.clear();
        g_planResult = {};
        Wh_Log(L"Desktop Berths: layout pass failed safely");
        return false;
    }
}

// ---------------------------------------------------------------------------
// Arrange hooks (adapted from Taskbar Split, GPL-3.0)
// ---------------------------------------------------------------------------

using ArrangeOverride_t = HRESULT(WINAPI*)(void*, void*,
                                           winrt::Windows::Foundation::Size,
                                           winrt::Windows::Foundation::Size*);
ArrangeOverride_t ArrangeOverride_Original = nullptr;
HWND EnsureTaskbarWindow();
void RequestRefresh();

using ElementArrange_t =
    HRESULT(WINAPI*)(void*, winrt::Windows::Foundation::Rect);
ElementArrange_t ElementArrange_Original = nullptr;

HRESULT WINAPI ElementArrange_Hook(void* self,
                                   winrt::Windows::Foundation::Rect rect) {
    if (g_useArrangePlan && !g_unloading) {
        try {
            FrameworkElement element{nullptr};
            reinterpret_cast<::IUnknown*>(self)->QueryInterface(
                winrt::guid_of<FrameworkElement>(), winrt::put_abi(element));
            if (element) {
                auto found = g_arrangePlan.find(winrt::get_abi(element));
                if (found != g_arrangePlan.end()) {
                    rect.X = found->second.x;
                }
            }
        } catch (...) {
        }
    }
    return ElementArrange_Original(self, rect);
}

bool EnsureArrangeHook() {
    if (ElementArrange_Original) return true;
    if (g_unloading) return false;
    try {
        Shapes::Rectangle rectangle;
        IUIElement element = rectangle;
        auto vtable = *reinterpret_cast<void***>(winrt::get_abi(element));
        auto arrange = reinterpret_cast<ElementArrange_t>(vtable[92]);
        if (!WindhawkUtils::SetFunctionHook(arrange, ElementArrange_Hook,
                                            &ElementArrange_Original)) {
            return false;
        }
        Wh_ApplyHookOperations();
        return true;
    } catch (...) {
        return false;
    }
}

void ApplyPostArrangePlan() {
    if (!g_planResult.ready) {
        g_layoutActive = false;
        RestoreAllSuppressed();
        g_separators.HideAll();
        return;
    }
    g_layoutActive = true;

    // Pinned visual suppression/restoration.
    bool pinnedHidden = g_settings.pinnedHidden.load();
    std::unordered_map<void*, bool> desired;
    for (auto const& [element, suppress] : g_planResult.pinnedStyles) {
        desired[winrt::get_abi(element)] = suppress;
        ApplyPinnedStyle(element, suppress && !pinnedHidden);
    }
    // Restore any button that was suppressed last pass but is no longer a
    // static-pinned button.
    for (auto it = g_suppressed.begin(); it != g_suppressed.end();) {
        auto element = it->second.button.get();
        if (!element || desired.find(it->first) == desired.end() ||
            !desired[it->first]) {
            RestoreSuppressedButton(it->second);
            it = g_suppressed.erase(it);
        } else {
            ++it;
        }
    }

    try {
        auto repeater = GetTaskbarRepeater();
        auto content = repeater && repeater.XamlRoot()
                           ? repeater.XamlRoot()
                                 .Content()
                                 .try_as<FrameworkElement>()
                           : nullptr;
        if (g_settings.separatorLine.load() && content &&
            !g_planResult.separatorPositions.empty()) {
            g_separators.Update(content, g_planResult.separatorPositions);
        } else {
            g_separators.HideAll();
        }
    } catch (...) {
    }
}

HRESULT WINAPI ArrangeOverride_Hook(
    void* self, void* context, winrt::Windows::Foundation::Size size,
    winrt::Windows::Foundation::Size* resultSize) {
    if (g_unloading || g_insideArrange) {
        bool saved = g_useArrangePlan;
        g_useArrangePlan = false;
        HRESULT result =
            ArrangeOverride_Original(self, context, size, resultSize);
        g_useArrangePlan = saved;
        return result;
    }
    struct ArrangeGuard {
        ArrangeGuard() { g_insideArrange = true; }
        ~ArrangeGuard() {
            g_useArrangePlan = false;
            g_arrangePlan.clear();
            g_planResult = {};
            g_insideArrange = false;
        }
    } guard;

    HWND window = EnsureTaskbarWindow();
    if (!window || !g_taskbarSubclassed ||
        GetWindowThreadProcessId(window, nullptr) != GetCurrentThreadId()) {
        return ArrangeOverride_Original(self, context, size, resultSize);
    }

    try {
        winrt::Windows::Foundation::IUnknown caller{nullptr};
        winrt::copy_from_abi(caller, self);
        auto layout = caller.try_as<winrt::Microsoft::UI::Xaml::Controls::Layout>();
        auto element = GetTaskbarRepeater();
        auto repeater =
            element ? element.try_as<winrt::Microsoft::UI::Xaml::Controls::ItemsRepeater>()
                    : nullptr;
        auto primary = repeater ? repeater.Layout() : nullptr;
        if (!layout || !primary ||
            layout.as<winrt::Windows::Foundation::IUnknown>() !=
                primary.as<winrt::Windows::Foundation::IUnknown>()) {
            return ArrangeOverride_Original(self, context, size, resultSize);
        }
    } catch (...) {
        return ArrangeOverride_Original(self, context, size, resultSize);
    }

    bool planReady = false;
    try {
        if (EnsureArrangeHook()) {
            planReady = BuildLayoutPlan();
            g_useArrangePlan = planReady;
        }
    } catch (...) {
        g_arrangePlan.clear();
        g_useArrangePlan = false;
        planReady = false;
    }

    HRESULT result =
        ArrangeOverride_Original(self, context, size, resultSize);
    g_useArrangePlan = false;

    if (!g_unloading) {
        try {
            ApplyPostArrangePlan();
        } catch (...) {
            Wh_Log(L"Desktop Berths: post-arrange pass failed safely");
        }
    }
    return result;
}

// ---------------------------------------------------------------------------
// TaskListButton hooks
// ---------------------------------------------------------------------------

using TaskListButton_UpdateVisualStates_t = void(WINAPI*)(void*);
TaskListButton_UpdateVisualStates_t TaskListButton_UpdateVisualStates_Original =
    nullptr;

FrameworkElement TaskListButtonElementFromSelf(void* self) {
    try {
        winrt::Windows::Foundation::IUnknown abiObject{nullptr};
        winrt::copy_from_abi(abiObject, static_cast<void**>(self) + 3);
        return abiObject.try_as<FrameworkElement>();
    } catch (...) {
        return nullptr;
    }
}

struct RunningStateCache {
    winrt::weak_ref<FrameworkElement> element;
    bool running = false;
    int pinned = -1;
};
std::unordered_map<void*, RunningStateCache> g_lastRunningState;

void WINAPI TaskListButton_UpdateVisualStates_Hook(void* self) {
    TaskListButton_UpdateVisualStates_Original(self);
    if (g_unloading) return;

    try {
        auto element = TaskListButtonElementFromSelf(self);
        if (!element) return;

        bool running = ButtonIsRunning(element);
        g_buttonInfoCache.erase(winrt::get_abi(element));
        auto resolved = ResolveButton(element, true);
        int pinned = resolved.pinned;
        if (pinned < 0 && !running) pinned = 1;

        for (auto it = g_lastRunningState.begin();
             it != g_lastRunningState.end();) {
            if (!it->second.element.get()) {
                it = g_lastRunningState.erase(it);
            } else {
                ++it;
            }
        }
        auto [entry, inserted] =
            g_lastRunningState.emplace(self, RunningStateCache{element, running, pinned});
        if (inserted || entry->second.element.get() != element ||
            entry->second.running != running ||
            entry->second.pinned != pinned) {
            entry->second = RunningStateCache{element, running, pinned};
            InvalidateCache();
            RequestRefresh();
        }

        // Re-assert static pinned appearance immediately after the button's
        // own visual states are applied.
        bool isPinnedStatic = g_layoutActive &&
                              (pinned == 1 || (pinned < 0 && !running)) &&
                              !g_settings.pinnedHidden.load();
        ApplyPinnedStyle(element, isPinnedStatic);
    } catch (...) {
    }
}

// ---------------------------------------------------------------------------
// Signature polling (catches desktop switch / window moved between desktops)
// ---------------------------------------------------------------------------

std::wstring ComputeLayoutSignature() {
    std::wstring signature;
    try {
        auto list = ReadDesktopList();
        wchar_t buffer[128];
        swprintf_s(buffer, L"D%zu:%d|", list.ids.size(), list.CurrentIndex());
        signature += buffer;
        for (auto const& id : list.ids) {
            signature.append(reinterpret_cast<wchar_t const*>(&id),
                             sizeof(GUID) / sizeof(wchar_t));
        }

        auto repeater = GetTaskbarRepeater();
        if (!repeater) return signature;
        auto children = RepeaterElements(repeater);
        for (auto const& child : children) {
            if (!IsTaskButton(child)) continue;
            auto resolved = ResolveButton(child, false);
            bool running = ButtonIsRunning(child);
            swprintf_s(buffer, L"|%p:%d:%d:%d:%d", winrt::get_abi(child),
                       running ? 1 : 0, resolved.pinned,
                       resolved.desktopGroup, 1);
            signature += buffer;
        }
    } catch (...) {
    }
    return signature;
}

std::wstring g_lastSignature;

void CheckAndRefreshOnChange() {
    if (g_unloading) return;
    std::wstring signature = ComputeLayoutSignature();
    if (signature != g_lastSignature) {
        g_lastSignature = std::move(signature);
        InvalidateCache();
        RequestRefresh();
    }
}

// ---------------------------------------------------------------------------
// Taskbar window, subclass, refresh
// ---------------------------------------------------------------------------

constexpr UINT_PTR kRefreshTimerId = 1;
constexpr UINT kRefreshTimerIntervalMs = 1000;

std::atomic<bool> g_refreshQueued{false};
std::atomic<bool> g_timerInstalled{false};
std::atomic<bool> g_viewHooksInstalled{false};

UINT RefreshMessage() {
    static UINT value =
        RegisterWindowMessageW(L"Windhawk_DesktopBerths_Refresh_" WH_MOD_ID);
    return value;
}

UINT RestoreMessage() {
    static UINT value =
        RegisterWindowMessageW(L"Windhawk_DesktopBerths_Restore_" WH_MOD_ID);
    return value;
}

LRESULT CALLBACK TaskbarSubclassProc(HWND window, UINT message, WPARAM wParam,
                                     LPARAM lParam, DWORD_PTR) {
    if (message == WM_TIMER && wParam == kRefreshTimerId) {
        CheckAndRefreshOnChange();
        return 0;
    }
    if (message == WM_NCDESTROY) {
        if (g_timerInstalled.exchange(false)) {
            KillTimer(window, kRefreshTimerId);
        }
        RestoreAllSuppressed();
        g_separators.Cleanup();
        ReleaseVDM();
        g_widgetsInvalidated = true;
        g_taskbarWindow = nullptr;
        g_taskbarSubclassed = false;
        g_refreshQueued = false;
        g_repeaterCacheInvalidated = true;
    }
    if (message == RefreshMessage()) {
        g_refreshQueued = false;
        if (!g_unloading) {
            InvalidateCache();
            try {
                if (auto repeater = GetTaskbarRepeater()) {
                    repeater.InvalidateArrange();
                }
            } catch (...) {
                Wh_Log(L"Desktop Berths: refresh failed, element disconnected");
            }
        }
        return 0;
    }
    if (message == RestoreMessage()) {
        if (g_timerInstalled.exchange(false)) {
            KillTimer(window, kRefreshTimerId);
        }
        RestoreAllSuppressed();
        g_separators.Cleanup();
        ReleaseVDM();
        try {
            if (auto repeater = GetTaskbarRepeater()) {
                // g_unloading disables rect rewriting during this layout.
                repeater.InvalidateArrange();
                repeater.UpdateLayout();
            }
        } catch (...) {
            Wh_Log(L"Desktop Berths: native layout refresh failed on unload");
        }
        return 0;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

HWND EnsureTaskbarWindow() {
    HWND window = g_taskbarWindow;
    if (window && !IsWindow(window)) {
        g_taskbarWindow = nullptr;
        g_taskbarSubclassed = false;
        g_refreshQueued = false;
        g_timerInstalled = false;
        g_repeaterCacheInvalidated = true;
        window = nullptr;
    }
    if (!window && !g_unloading) {
        window = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (window) {
            DWORD processId = 0;
            GetWindowThreadProcessId(window, &processId);
            if (processId != GetCurrentProcessId()) window = nullptr;
        }
        if (window) g_taskbarWindow = window;
    }
    if (window && !g_taskbarSubclassed && !g_unloading &&
        GetWindowThreadProcessId(window, nullptr) == GetCurrentThreadId() &&
        WindhawkUtils::SetWindowSubclassFromAnyThread(window,
                                                      TaskbarSubclassProc, 0)) {
        g_taskbarSubclassed = true;
        if (g_unloading && g_taskbarSubclassed.exchange(false)) {
            WindhawkUtils::RemoveWindowSubclassFromAnyThread(window,
                                                             TaskbarSubclassProc);
        }
        if (!g_unloading && !g_timerInstalled.exchange(true)) {
            SetTimer(window, kRefreshTimerId, kRefreshTimerIntervalMs, nullptr);
        }
    }
    return window;
}

void RequestRefresh() {
    if (g_unloading) return;
    HWND window = g_taskbarWindow;
    if (!window || !g_taskbarSubclassed || g_refreshQueued.exchange(true)) {
        return;
    }
    if (!PostMessageW(window, RefreshMessage(), 0, 0)) {
        g_refreshQueued = false;
    }
}

// ---------------------------------------------------------------------------
// Symbol hooks
// ---------------------------------------------------------------------------

// CTaskBand::CurrentVirtualDesktopChanged gives an immediate refresh on
// desktop switch; polling still covers window moves and desktop changes.
using CTaskBand_CurrentVirtualDesktopChanged_t =
    HRESULT(WINAPI*)(void*, void*, void*);
CTaskBand_CurrentVirtualDesktopChanged_t
    CTaskBand_CurrentVirtualDesktopChanged_Original = nullptr;
HRESULT WINAPI CTaskBand_CurrentVirtualDesktopChanged_Hook(void* pThis,
                                                          void* oldDesktop,
                                                          void* newDesktop) {
    HRESULT hr = CTaskBand_CurrentVirtualDesktopChanged_Original(
        pThis, oldDesktop, newDesktop);
    CheckAndRefreshOnChange();
    return hr;
}

using CTaskBand_CurrentVirtualDesktopChangedPre24H2_t =
    HRESULT(WINAPI*)(void*, void*, void*, void*);
CTaskBand_CurrentVirtualDesktopChangedPre24H2_t
    CTaskBand_CurrentVirtualDesktopChangedPre24H2_Original = nullptr;
HRESULT WINAPI CTaskBand_CurrentVirtualDesktopChangedPre24H2_Hook(
    void* pThis, void* objectArray, void* oldDesktop, void* newDesktop) {
    HRESULT hr = CTaskBand_CurrentVirtualDesktopChangedPre24H2_Original(
        pThis, objectArray, oldDesktop, newDesktop);
    CheckAndRefreshOnChange();
    return hr;
}

CTaskBand_CurrentVirtualDesktopChanged_t
    CTaskBand_CurrentVirtualDesktopChangedAnimated_Original = nullptr;
HRESULT WINAPI CTaskBand_CurrentVirtualDesktopChangedAnimated_Hook(
    void* pThis, void* oldDesktop, void* newDesktop) {
    HRESULT hr = CTaskBand_CurrentVirtualDesktopChangedAnimated_Original(
        pThis, oldDesktop, newDesktop);
    CheckAndRefreshOnChange();
    return hr;
}

bool HookTaskbarHostSymbols() {
    HMODULE module =
        LoadLibraryExW(L"taskbar.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module) return false;
    WindhawkUtils::SYMBOL_HOOK taskbarDllHooks[] = {
        {{LR"(const CTaskBand::`vftable'{for `ITaskListWndSite'})"},
         &CTaskBand_ITaskListWndSite_vftable},
        {{LR"(public: virtual class std::shared_ptr<class TaskbarHost> __cdecl CTaskBand::GetTaskbarHost(void)const )"},
         &CTaskBand_GetTaskbarHost_Original},
        {{LR"(public: int __cdecl TaskbarHost::FrameHeight(void)const )"},
         &TaskbarHost_FrameHeight_Original},
        {{LR"(public: void __cdecl std::_Ref_count_base::_Decref(void))"},
         &RefCount_Decref_Original},
        {{LR"(public: virtual long __cdecl CTaskBand::CurrentVirtualDesktopChanged(struct IVirtualDesktop *,struct IVirtualDesktop *))"},
         &CTaskBand_CurrentVirtualDesktopChanged_Original,
         CTaskBand_CurrentVirtualDesktopChanged_Hook,
         true},
        {{LR"(public: virtual long __cdecl CTaskBand::CurrentVirtualDesktopChanged(struct IObjectArray *,struct IVirtualDesktop *,struct IVirtualDesktop *))"},
         &CTaskBand_CurrentVirtualDesktopChangedPre24H2_Original,
         CTaskBand_CurrentVirtualDesktopChangedPre24H2_Hook,
         true},
        {{LR"(public: virtual long __cdecl CTaskBand::CurrentVirtualDesktopChangedAnimated(struct IVirtualDesktop *,struct IVirtualDesktop *))"},
         &CTaskBand_CurrentVirtualDesktopChangedAnimated_Original,
         CTaskBand_CurrentVirtualDesktopChangedAnimated_Hook,
         true},
    };
    return WindhawkUtils::HookSymbols(module, taskbarDllHooks,
                                      ARRAYSIZE(taskbarDllHooks));
}

bool HookTaskbarViewSymbols(HMODULE module) {
    WindhawkUtils::SYMBOL_HOOK taskbarViewHooks[] = {
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::Taskbar::implementation::TaskbarCollapsibleLayout,struct winrt::Microsoft::UI::Xaml::Controls::IVirtualizingLayoutOverrides>::ArrangeOverride(void *,struct winrt::Windows::Foundation::Size,struct winrt::Windows::Foundation::Size *))"},
         &ArrangeOverride_Original,
         ArrangeOverride_Hook},
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::Taskbar::implementation::TaskListButton,struct winrt::Taskbar::ITaskListButton>::get_IsRunning(bool *))"},
         &TaskListButton_GetIsRunning_Original,
         nullptr,
         true},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskListButton::UpdateVisualStates(void))"},
         &TaskListButton_UpdateVisualStates_Original,
         TaskListButton_UpdateVisualStates_Hook,
         true},
        // View-model bridge (addresses only, nothing is hooked). Optional:
        // without them buttons stay in the running zone at native order.
        {{LR"(const winrt::impl::produce<struct winrt::Taskbar::implementation::TaskListWindowViewModel,struct winrt::Taskbar::ITaskListWindowViewModel>::`vftable')"},
         &TaskListWindowViewModel_ITaskListWindowViewModel_vftable,
         nullptr,
         true},
        {{LR"(const winrt::impl::produce<struct winrt::Taskbar::implementation::TaskListWindowViewModel,struct winrt::Taskbar::ITaskbarAppItemViewModel>::`vftable')"},
         &TaskListWindowViewModel_ITaskbarAppItemViewModel_vftable,
         nullptr,
         true},
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::Taskbar::implementation::TaskListWindowViewModel,struct winrt::Taskbar::ITaskListWindowViewModel>::get_TaskItem(void * *))"},
         &ITaskListWindowViewModel_get_TaskItem,
         nullptr,
         true},
        {{LR"(const winrt::impl::produce<struct winrt::Taskbar::implementation::TaskListGroupViewModel,struct winrt::Taskbar::ITaskbarAppItemViewModel>::`vftable')"},
         &TaskListGroupViewModel_ITaskbarAppItemViewModel_vftable,
         nullptr,
         true},
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::Taskbar::implementation::TaskListGroupViewModel,struct winrt::Taskbar::ITaskbarAppItemViewModel>::get_TaskGroup(void * *))"},
         &TaskListGroupViewModel_get_TaskGroup,
         nullptr,
         true},
        {{LR"(const winrt::impl::produce<struct winrt::Taskbar::implementation::TaskListGroupViewModel,struct winrt::Taskbar::ITaskListGroupViewModel>::`vftable')"},
         &TaskListGroupViewModel_ITaskListGroupViewModel_vftable,
         nullptr,
         true},
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::Taskbar::implementation::TaskListWindowViewModel,struct winrt::Taskbar::ITaskbarAppItemViewModel>::get_IsPinned(bool *))"},
         &TaskListWindowViewModel_AppItem_get_IsPinned,
         nullptr,
         true},
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::Taskbar::implementation::TaskListWindowViewModel,struct winrt::Taskbar::ITaskListWindowViewModel>::get_IsPinned(bool *))"},
         &TaskListWindowViewModel_Window_get_IsPinned,
         nullptr,
         true},
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::Taskbar::implementation::TaskListGroupViewModel,struct winrt::Taskbar::ITaskbarAppItemViewModel>::get_IsPinned(bool *))"},
         &TaskListGroupViewModel_AppItem_get_IsPinned,
         nullptr,
         true},
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::Taskbar::implementation::TaskListGroupViewModel,struct winrt::Taskbar::ITaskListGroupViewModel>::get_IsPinned(bool *))"},
         &TaskListGroupViewModel_Group_get_IsPinned,
         nullptr,
         true},
    };
    bool result =
        WindhawkUtils::HookSymbols(module, taskbarViewHooks,
                                   ARRAYSIZE(taskbarViewHooks));
    Wh_Log(L"Desktop Berths: ArrangeOverride %s, IsRunning %s, "
           L"UpdateVisualStates %s, view-model bridge %s, IsPinned %s",
           ArrangeOverride_Original ? L"ok" : L"missing",
           TaskListButton_GetIsRunning_Original ? L"ok" : L"missing",
           TaskListButton_UpdateVisualStates_Original ? L"ok" : L"missing",
           IsViewModelBridgeAvailable() ? L"ok" : L"missing",
           IsPinnedStateAvailable() ? L"ok" : L"missing");
    return result && ArrangeOverride_Original;
}

HMODULE CurrentTaskbarViewModule() {
    if (HMODULE module = GetModuleHandleW(L"Taskbar.View.dll")) return module;
    return GetModuleHandleW(L"ExplorerExtensions.dll");
}

void TryHookLoadedTaskbarView(HMODULE loadedModule) {
    HMODULE taskbarView = CurrentTaskbarViewModule();
    if (taskbarView && taskbarView == loadedModule &&
        !g_viewHooksInstalled.exchange(true)) {
        if (!HookTaskbarViewSymbols(taskbarView)) {
            Wh_Log(L"Desktop Berths: failed to hook taskbar view symbols");
        }
        Wh_ApplyHookOperations();
    }
}

using LoadLibraryExW_t = decltype(&LoadLibraryExW);
LoadLibraryExW_t LoadLibraryExW_Original = nullptr;

HMODULE WINAPI LoadLibraryExW_Hook(LPCWSTR fileName, HANDLE file, DWORD flags) {
    HMODULE module = LoadLibraryExW_Original(fileName, file, flags);
    if (module) TryHookLoadedTaskbarView(module);
    return module;
}

// ---------------------------------------------------------------------------
// Mod lifecycle
// ---------------------------------------------------------------------------

BOOL Wh_ModInit() {
    Wh_Log(L"Desktop Berths: init");
    LoadSettings();
    if (!HookTaskbarHostSymbols()) {
        Wh_Log(L"Desktop Berths: failed to hook taskbar.dll");
        return FALSE;
    }
    if (HMODULE module = CurrentTaskbarViewModule()) {
        g_viewHooksInstalled = true;
        if (!HookTaskbarViewSymbols(module)) return FALSE;
    } else {
        HMODULE kernelBase = GetModuleHandleW(L"kernelbase.dll");
        auto loadLibrary =
            kernelBase ? reinterpret_cast<LoadLibraryExW_t>(
                             GetProcAddress(kernelBase, "LoadLibraryExW"))
                       : nullptr;
        if (!loadLibrary ||
            !WindhawkUtils::SetFunctionHook(loadLibrary, LoadLibraryExW_Hook,
                                            &LoadLibraryExW_Original)) {
            return FALSE;
        }
    }
    return TRUE;
}

void Wh_ModAfterInit() {
    HWND window = EnsureTaskbarWindow();
    if (window && !g_taskbarSubclassed &&
        WindhawkUtils::SetWindowSubclassFromAnyThread(window,
                                                      TaskbarSubclassProc, 0)) {
        g_taskbarSubclassed = true;
        if (g_unloading && g_taskbarSubclassed.exchange(false)) {
            WindhawkUtils::RemoveWindowSubclassFromAnyThread(window,
                                                             TaskbarSubclassProc);
        }
        if (!g_unloading && !g_timerInstalled.exchange(true)) {
            SetTimer(window, kRefreshTimerId, kRefreshTimerIntervalMs, nullptr);
        }
    }
    if (!g_viewHooksInstalled) {
        if (HMODULE module = CurrentTaskbarViewModule()) {
            TryHookLoadedTaskbarView(module);
        }
    }
    CheckAndRefreshOnChange();
    RequestRefresh();
}

void Wh_ModBeforeUninit() {
    g_unloading = true;
    HWND window = g_taskbarWindow;
    if (window && g_taskbarSubclassed) {
        SendMessageW(window, RestoreMessage(), 0, 0);
    }
    if (window && g_taskbarSubclassed.exchange(false)) {
        WindhawkUtils::RemoveWindowSubclassFromAnyThread(window,
                                                         TaskbarSubclassProc);
    }
}

void Wh_ModUninit() {
    g_suppressed.clear();
    g_lastRunningState.clear();
    g_buttonInfoCache.clear();
    g_repeaterCache = nullptr;
    g_widgetsCache = nullptr;
    g_widgetsFrame = nullptr;
    Wh_Log(L"Desktop Berths: uninit");
}

void Wh_ModSettingsChanged() {
    LoadSettings();
    g_widgetsInvalidated = true;
    InvalidateCache();
    RequestRefresh();
}
