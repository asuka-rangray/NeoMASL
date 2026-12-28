#include "window_settings.h"

using namespace std;

// Test windows also use proc(). Only the real player owns the INI.
HWND settingsOwner;
Path settingsFile;

void saveWindowSettings(HWND hwnd, const WINDOWPLACEMENT *saved)
{
    WINDOWPLACEMENT p{sizeof(p)};
    if (hwnd != settingsOwner || !GetWindowPlacement(hwnd, &p))
        return;
    if (saved)
        p = *saved;
    const RECT r = p.rcNormalPosition;
    bool zoom = saved ? p.showCmd == SW_SHOWMAXIMIZED
                      : IsZoomed(hwnd) || (IsIconic(hwnd) && (p.flags & WPF_RESTORETOMAXIMIZED));
    wchar_t fields[256]{};
    swprintf_s(fields, L"X=%ld%cY=%ld%cWidth=%ld%cHeight=%ld%cMaximized=%d%c", r.left, 0, r.top, 0, r.right - r.left, 0,
               r.bottom - r.top, 0, int(zoom), 0);
    WritePrivateProfileSectionW(L"Window", fields, settingsFile.c_str());
}

void showPlayerWindow(HWND hwnd)
{
    settingsOwner = hwnd;
    auto read = [](LPCWSTR key, int fallback) {
        wchar_t value[48]{};
        GetPrivateProfileStringW(L"Window", key, L"", value, 48, settingsFile.c_str());
        wchar_t *end = nullptr;
        long n = wcstol(value, &end, 10);
        return end != value && !*end && n >= -1000000 && n <= 1000000 ? int(n) : fallback;
    };
    int x = read(L"X", INT_MIN), y = read(L"Y", INT_MIN);
    int width = read(L"Width", 0), height = read(L"Height", 0);
    WINDOWPLACEMENT p{sizeof(p)};
    if (x != INT_MIN && y != INT_MIN && width >= 100 && height >= 50 && width <= 65536 && height <= 65536 &&
        GetWindowPlacement(hwnd, &p))
    {
        // Both placement APIs use workspace coordinates. Do not mix these
        // with GetWindowRect, which would drift with a top/left taskbar.
        RECT r{x, y, x + width, y + height};
        MONITORINFO mi{sizeof(mi)};
        if (GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi))
        {
            LONG left = mi.rcMonitor.left, top = mi.rcMonitor.top;
            LONG w = mi.rcWork.right - mi.rcWork.left, h = mi.rcWork.bottom - mi.rcWork.top;
            if (r.right < left + 64 || r.left > left + w - 64 || r.top < top - 8 || r.top > top + h - 40)
            {
                width = min<LONG>(width, w);
                height = min<LONG>(height, h);
                x = clamp<LONG>(x, left, left + w - width);
                y = clamp<LONG>(y, top, top + h - height);
            }
        }
        p.rcNormalPosition = {x, y, x + width, y + height};
        p.showCmd = read(L"Maximized", 0) == 1 ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
        if (SetWindowPlacement(hwnd, &p))
            return;
    }
    ShowWindow(hwnd, SW_SHOWNORMAL);
}
