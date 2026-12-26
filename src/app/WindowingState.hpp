#pragma once

namespace kujira {

// The frameless/fullscreen windowing flag cluster, grouped once — the
// TopBarState / NavigationState pattern. Ownership: App; every flag is read and
// written by the window-management paths only. (The manual-drag coordinate
// bookkeeping — win_drag_start_gx_ et al — stays in App: data, not flags.)
struct WindowingState {
    bool fullscreen = false;
    bool maximized = false;
    bool vsync = false;
    bool manual_drag = false; // X11: handle TopBar drag + double-click maximize in-app
    bool drag_pending = false;
    bool dragging = false;
    bool fs_topbar_visible = false;
};

} // namespace kujira
