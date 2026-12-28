#include "theme.h"
#include <dwmapi.h>
#include <commctrl.h>
#pragma comment(lib, "comctl32.lib")
#include <uxtheme.h>
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "advapi32.lib")

namespace theme
{
namespace
{
constexpr COLORREF panel = RGB(33, 34, 37), ink = RGB(240, 241, 243), hover = RGB(60, 63, 69);
struct Brushes
{
    HBRUSH background = CreateSolidBrush(panel), selected = CreateSolidBrush(hover);
    ~Brushes()
    {
        DeleteObject(background);
        DeleteObject(selected);
    }
} brushes;

// Keep native button input, default action and accessibility. Only replace painting.
LRESULT CALLBACK buttonProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR hot)
{
    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(w, buttonProc, id);
    if (msg == WM_MOUSEMOVE && !hot)
    {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
        if (TrackMouseEvent(&track))
        {
            SetWindowSubclass(w, buttonProc, id, 1);
            InvalidateRect(w, nullptr, FALSE);
        }
    }
    if (msg == WM_MOUSELEAVE)
    {
        SetWindowSubclass(w, buttonProc, id, 0);
        InvalidateRect(w, nullptr, FALSE);
    }
    if (!dark)
        return DefSubclassProc(w, msg, wp, lp);
    // The standard button can paint synchronously during a state change.
    if (msg == BM_SETSTATE || msg == BM_SETSTYLE || msg == WM_SETFOCUS || msg == WM_KILLFOCUS ||
        msg == WM_ENABLE || msg == WM_UPDATEUISTATE)
    {
        auto result = DefSubclassProc(w, msg, wp, lp);
        RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
        return result;
    }
    if (msg == WM_ERASEBKGND)
        return TRUE;
    if (msg != WM_PAINT && msg != WM_PRINTCLIENT)
        return DefSubclassProc(w, msg, wp, lp);

    PAINTSTRUCT ps{};
    HDC dc = msg == WM_PAINT ? BeginPaint(w, &ps) : reinterpret_cast<HDC>(wp);
    int saved = SaveDC(dc);
    RECT r;
    GetClientRect(w, &r);
    bool pressed = (SendMessageW(w, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
    bool primary = (GetWindowLongPtrW(w, GWL_STYLE) & BS_TYPEMASK) == BS_DEFPUSHBUTTON;
    bool enabled = IsWindowEnabled(w);
    int edge = MulDiv(1, GetDpiForWindow(w), 96);
    auto brush = (HBRUSH)GetStockObject(DC_BRUSH);
    SetDCBrushColor(dc, primary && enabled ? RGB(118, 191, 244) : RGB(112, 115, 120));
    FillRect(dc, &r, brush);
    InflateRect(&r, -edge, -edge);
    SetDCBrushColor(dc, pressed ? RGB(44, 47, 52) : hot && enabled ? RGB(82, 86, 94) : hover);
    FillRect(dc, &r, brush);
    wchar_t caption[128]{};
    GetWindowTextW(w, caption, int(std::size(caption)));
    SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(w, WM_GETFONT, 0, 0)));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, enabled ? ink : RGB(160, 162, 165));
    auto cues = SendMessageW(w, WM_QUERYUISTATE, 0, 0);
    DrawTextW(dc, caption, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE |
              ((cues & UISF_HIDEACCEL) ? DT_HIDEPREFIX : 0));
    if (GetFocus() == w && !(cues & UISF_HIDEFOCUS))
    {
        InflateRect(&r, -2 * edge, -2 * edge);
        DrawFocusRect(dc, &r);
    }
    RestoreDC(dc, saved);
    if (msg == WM_PAINT)
        EndPaint(w, &ps);
    return 0;
}

struct Item
{
    bool top;
    std::wstring name, hint;
};
std::vector<Item> entries;

void decorate(HMENU menu, bool top)
{
    MENUINFO info{sizeof(info), MIM_BACKGROUND};
    info.hbrBack = brushes.background;
    SetMenuInfo(menu, &info);
    for (int i = 0; i < GetMenuItemCount(menu); ++i)
    {
        MENUITEMINFOW mi{sizeof(mi)};
        mi.fMask = MIIM_FTYPE | MIIM_SUBMENU | MIIM_STRING;
        if (!GetMenuItemInfoW(menu, i, TRUE, &mi))
            continue;
        if (mi.hSubMenu)
            decorate(mi.hSubMenu, false);
        std::wstring text(mi.cch + 1, 0);
        mi.dwTypeData = text.data();
        mi.cch = UINT(text.size());
        GetMenuItemInfoW(menu, i, TRUE, &mi);
        text.resize(mi.cch);
        auto tab = text.find(L'\t');
        entries.push_back({top, text.substr(0, tab), tab == text.npos ? L"" : text.substr(tab + 1)});
        mi.fMask = MIIM_FTYPE | MIIM_DATA;
        if (mi.fType & MFT_SEPARATOR)
        {
            mi.fMask |= MIIM_STATE;
            mi.fState = MFS_DISABLED;
        }
        mi.fType = MFT_OWNERDRAW;
        mi.dwItemData = entries.size();
        SetMenuItemInfoW(menu, i, TRUE, &mi);
    }
}
}

bool useDark()
{
    HIGHCONTRASTW contrast{sizeof(contrast)};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
        (contrast.dwFlags & HCF_HIGHCONTRASTON))
        return false;
    if (mode)
        return mode == 2;
    DWORD light = 1, size = sizeof(light);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size) == ERROR_SUCCESS && !light;
}

void title(HWND w)
{
    dark = useDark();
    BOOL enabled = dark;
    if (FAILED(DwmSetWindowAttribute(w, DWMWA_USE_IMMERSIVE_DARK_MODE, &enabled, sizeof(enabled))))
        DwmSetWindowAttribute(w, 19, &enabled, sizeof(enabled));
    COLORREF color = dark ? panel : DWMWA_COLOR_DEFAULT;
    DwmSetWindowAttribute(w, DWMWA_CAPTION_COLOR, &color, sizeof(color));
    color = dark ? ink : DWMWA_COLOR_DEFAULT;
    DwmSetWindowAttribute(w, DWMWA_TEXT_COLOR, &color, sizeof(color));
}

void styleMenu(HMENU menu)
{
    entries.clear();
    dark = useDark();
    if (dark)
        decorate(menu, true);
}

LRESULT menuMessage(HWND w, UINT msg, WPARAM key, LPARAM lp)
{
    if (msg == WM_MENUCHAR)
    {
        auto menu = reinterpret_cast<HMENU>(lp);
        for (int i = 0; i < GetMenuItemCount(menu); ++i)
        {
            MENUITEMINFOW mi{sizeof(mi)};
            mi.fMask = MIIM_DATA;
            if (!GetMenuItemInfoW(menu, i, TRUE, &mi) || !mi.dwItemData || mi.dwItemData > entries.size())
                continue;
            auto &name = entries[mi.dwItemData - 1].name;
            auto pos = name.find(L'&');
            if (pos != name.npos && pos + 1 < name.size() && towupper(name[pos + 1]) == towupper(LOWORD(key)))
                return MAKELRESULT(i, MNC_EXECUTE);
        }
        return 0;
    }
    auto measure = msg == WM_MEASUREITEM ? reinterpret_cast<MEASUREITEMSTRUCT *>(lp) : nullptr;
    auto draw = measure ? nullptr : reinterpret_cast<DRAWITEMSTRUCT *>(lp);
    if ((measure ? measure->CtlType : draw->CtlType) != ODT_MENU)
        return 0;
    auto index = measure ? measure->itemData : draw->itemData;
    if (!index || index > entries.size())
        return 0;
    auto &item = entries[index - 1];
    UINT dpi = GetDpiForWindow(w);
    auto px = [dpi](int n) { return MulDiv(n, dpi, 96); };
    HDC dc = measure ? GetDC(w) : draw->hDC;
    int saved = SaveDC(dc);
    NONCLIENTMETRICSW metrics{sizeof(metrics)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi);
    auto font = CreateFontIndirectW(&metrics.lfMenuFont);
    SelectObject(dc, font);
    if (measure)
    {
        RECT bounds{};
        DrawTextW(dc, item.name.c_str(), -1, &bounds, DT_CALCRECT | DT_SINGLELINE);
        SIZE hint{};
        GetTextExtentPoint32W(dc, item.hint.c_str(), int(item.hint.size()), &hint);
        measure->itemWidth = bounds.right + hint.cx + px(item.top ? 10 : item.hint.empty() ? 48 : 70);
        measure->itemHeight = item.name.empty() ? px(9) : std::max<LONG>(bounds.bottom + px(6), px(item.top ? 22 : 26));
    }
    else
    {
        RECT r = draw->rcItem;
        bool dim = draw->itemState & (ODS_DISABLED | ODS_GRAYED);
        bool hot = draw->itemState & (ODS_SELECTED | ODS_HOTLIGHT);
        FillRect(dc, &r, hot && !dim ? brushes.selected : brushes.background);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, dim ? RGB(152, 154, 160) : ink);
        UINT flags = DT_SINGLELINE | DT_VCENTER | ((draw->itemState & ODS_NOACCEL) ? DT_HIDEPREFIX : 0);
        if (item.name.empty())
        {
            r.top = (r.top + r.bottom) / 2;
            r.bottom = r.top + 1;
            InflateRect(&r, -px(9), 0);
            FillRect(dc, &r, brushes.selected);
        }
        else
        {
            if (!item.top)
            {
                r.left += px(7);
                if (draw->itemState & ODS_CHECKED)
                    DrawTextW(dc, L"✓", -1, &r, flags);
                r.left += px(21);
                r.right -= px(22);
                DrawTextW(dc, item.hint.c_str(), -1, &r, flags | DT_RIGHT);
            }
            DrawTextW(dc, item.name.c_str(), -1, &r, flags | (item.top ? DT_CENTER : DT_LEFT));
        }
    }
    RestoreDC(dc, saved);
    DeleteObject(font);
    if (measure)
        ReleaseDC(w, dc);
    return TRUE;
}

INT_PTR dialog(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (!dark)
        return 0;
    switch (msg)
    {
    case WM_INITDIALOG:
        title(w);
        SetWindowTheme(GetDlgItem(w, 1001), L"DarkMode_Explorer", nullptr);
        for (int id : {IDOK, IDCANCEL})
            if (auto child = GetDlgItem(w, id))
                SetWindowSubclass(child, buttonProc, 1, 0);
        break;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT: {
        auto dc = reinterpret_cast<HDC>(wp);
        bool edit = msg != WM_CTLCOLORDLG && GetDlgCtrlID(reinterpret_cast<HWND>(lp)) == 1001;
        SetTextColor(dc, ink);
        SetBkColor(dc, edit ? hover : panel);
        return reinterpret_cast<INT_PTR>(edit ? brushes.selected : brushes.background);
    }
    }
    return 0;
}
} // namespace theme
