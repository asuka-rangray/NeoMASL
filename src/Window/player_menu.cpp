#include "player_menu.h"
#include "theme.h"
#include "window_settings.h"
#include "../Audio/player_volume.h"
#include "../Application/playback.h"
#include "../Scenario/play_options.h"
#include "../Audio/audio.h"
#include <sstream>

using namespace std;

namespace ui
{
bool stopped = false, inactive = false;
constexpr int speeds[] = {50, 75, 100, 125, 150, 200}, zooms[] = {50, 100, 150, 200, 300, 400},
              sizes[] = {32, 64, 128, 256};
vector<Path> history;
bool full = false;
WINDOWPLACEMENT normal{sizeof(normal)};
LONG_PTR normalStyle;
HMENU bar;
wstring ini(const wchar_t *key)
{
    vector<wchar_t> text(32768);
    GetPrivateProfileStringW(L"Player", key, L"", text.data(), DWORD(text.size()), settingsFile.c_str());
    return text.data();
}
bool write(const wchar_t *key, const wstring &value)
{
    return WritePrivateProfileStringW(L"Player", key, value.c_str(), settingsFile.c_str()) != 0;
}
wstring historyKey(int i)
{
    return L"Recent" + to_wstring(i + 1);
}
void settings(bool save)
{
    if (settingsFile.empty())
        return;
    if (save)
    {
        HANDLE f = CreateFileW(settingsFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE)
        {
            DWORD n;
            WORD bom = 0xfeff;
            WriteFile(f, &bom, 2, &n, nullptr);
            CloseHandle(f);
        }
    }
    bool ok = true;
    auto field = [&](const wchar_t *key, auto &v, int lo = 0, int hi = 1) {
        if (save)
        {
            ok &= write(key, to_wstring(int(v)));
            return;
        }
        auto s = ini(key);
        wchar_t *end;
        auto n = wcstol(s.c_str(), &end, 10);
        if (!s.empty() && !*end && n >= lo && n <= hi)
            v = static_cast<remove_reference_t<decltype(v)>>(n);
    };
    field(L"AutoLoop", autoLoop);
    field(L"Stretch", prefs.stretch);
    field(L"Aspect", prefs.aspect);
    field(L"Smooth", prefs.smooth);
    field(L"Theme", theme::mode, 0, 2);
    field(L"Debug", prefs.debug);
    field(L"LegacyMMS", prefs.legacyMms);
    field(L"LegacyMSL", prefs.legacyMsl);
    field(L"ShowIntro", prefs.showIntro);
    field(L"MultiTask", prefs.multi);
    field(L"SkipFrame", prefs.skip);
    field(L"Volume", prefs.volume, 0, 100);
    field(L"Mute", prefs.mute);
    field(L"Zoom", prefs.zoom, 50, 400);
    field(L"Speed", prefs.speed, 50, 200);
    field(L"CacheMB", prefs.cacheMB, 32, 256);
    field(L"FullScreen", full);
    if (save)
    {
        ok &= write(L"Options", prefs.arguments);
        for (int i = 0; i < 10; i++)
            ok &= write(historyKey(i).c_str(), i < history.size() ? history[i].wstring() : L"");
        if (!ok)
            OutputDebugStringW(L"NeoMASL.ini write failed\n");
    }
    else
    {
        prefs.parse(ini(L"Options"));
        for (int i = 0; i < 10; i++)
        {
            auto s = ini(historyKey(i).c_str());
            if (!s.empty())
                history.emplace_back(s);
        }
        cacheBudget = size_t(prefs.cacheMB) << 20;
    }
}
void remember(Path p)
{
    if (settingsFile.empty())
        return;
    error_code ec;
    auto absolute = fs::absolute(p, ec);
    if (!ec)
        p = absolute;
    erase_if(history, [&](const Path &v) { return !_wcsicmp(p.c_str(), v.c_str()); });
    history.insert(history.begin(), p);
    if (history.size() > 10)
        history.resize(10);
}
wstring safe(wstring s)
{
    for (size_t i = 0; (i = s.find('&', i)) != wstring::npos; i += 2)
        s.insert(i, 1, '&');
    return s;
}
void add(HMENU h, UINT id, wstring text, bool mark = false, bool enabled = true)
{
    AppendMenuW(h, MF_STRING | (mark ? MF_CHECKED : 0) | (enabled ? 0 : MF_GRAYED), id, text.c_str());
}
HMENU sub(HMENU h, LPCWSTR name)
{
    HMENU m = CreatePopupMenu();
    AppendMenuW(h, MF_POPUP, UINT_PTR(m), name);
    return m;
}
void sep(HMENU h)
{
    AppendMenuW(h, MF_SEPARATOR, 0, nullptr);
}
HMENU build()
{
    HMENU b = CreateMenu();
    HMENU f = sub(b, L"ファイル(&F)");
    add(f, Open, L"開く…\tO");
    auto recent = sub(f, L"最近開いたファイル");
    if (history.empty())
        add(recent, 0, L"履歴なし", false, false);
    for (unsigned i = 0; i < history.size(); ++i)
        add(recent, Recent + i, to_wstring(i + 1) + L"  " + safe(history[i].wstring()));
    sep(recent);
    add(recent, ClearHistory, L"履歴を消去");
    sep(f);
    add(f, Play, L"再生", false, !items.empty());
    add(f, Stop, L"停止", false, bool(current));
    sep(f);
    add(f, Info, L"作品情報…", false, bool(current));
    add(f, Script, L"シナリオを表示…", false, bool(current));
    sep(f);
    add(f, Quit, L"終了\tAlt+F4");
    auto p = sub(b, L"再生(&P)");
    add(p, 'P', paused ? L"再開\tP" : L"一時停止\tP", paused, bool(current));
    add(p, 'R', L"最初から\tR", false, !items.empty());
    add(p, VK_LEFT, L"前の作品\t←", false, items.size() > 1);
    add(p, VK_RIGHT, L"次の作品\t→", false, items.size() > 1);
    HMENU list = sub(p, L"再生リスト");
    if (items.empty())
        add(list, 0, L"作品なし", false, false);
    HMENU part = list;
    for (unsigned i = 0; i < items.size() && i < 65535 - List; i++)
    {
        if (items.size() > 30 && i % 30 == 0)
            part = sub(list, (to_wstring(i + 1) + L" ～ " + to_wstring(min<size_t>(i + 30, items.size()))).c_str());
        add(part, List + i,
            to_wstring(i + 1) + L"  " + safe(items[i].name) + L"  (" + safe(items[i].file.filename().wstring()) + L")",
            i == selected);
    }
    sep(p);
    add(p, 'L', L"自動ループ\tL", autoLoop);
    auto speed = sub(p, L"再生速度（変更時に再スタート）");
    for (int i = 0; i < size(speeds); i++)
        add(speed, Speed + i, to_wstring(speeds[i]) + L"%", prefs.speed == speeds[i]);
    auto vol = sub(p, L"音量");
    add(vol, Mute, L"ミュート\tCtrl+M", prefs.mute);
    sep(vol);
    for (int i = 10; i >= 0; i--)
        add(vol, Volume + i, to_wstring(i * 10) + L"%", prefs.volume == i * 10);
    auto view = sub(b, L"表示(&V)");
    add(view, Stretch, L"ウィンドウに合わせる", prefs.stretch);
    auto zoom = sub(view, L"表示倍率");
    for (int i = 0; i < size(zooms); i++)
        add(zoom, Zoom + i, to_wstring(zooms[i]) + L"%", !prefs.stretch && prefs.zoom == zooms[i]);
    add(view, Aspect, L"縦横比を維持", prefs.aspect, prefs.stretch);
    add(view, Smooth, L"滑らかに補間", prefs.smooth);
    add(view, Full, L"全画面\tF11", full);
    auto appearance = sub(view, L"テーマ");
    add(appearance, ThemeSystem, L"Windows に合わせる", theme::mode == 0);
    add(appearance, ThemeLight, L"ライト", theme::mode == 1);
    add(appearance, ThemeDark, L"ダーク", theme::mode == 2);
    auto opt = sub(b, L"設定(&S)");
    add(opt, LegacyMsl, L"MSL を互換方式で開く", prefs.legacyMsl);
    add(opt, LegacyMms, L"MMS を互換方式で開く", prefs.legacyMms);
    add(opt, ShowIntro, L"起動コメントを表示", prefs.showIntro, !prefs.legacyMsl || !prefs.legacyMms);
    add(opt, Args, L"作品の起動オプション…");
    add(opt, Skip, L"遅れたフレームをスキップ", prefs.skip);
    add(opt, Debug, L"デバッグ情報を表示", prefs.debug);
    add(opt, Multi, L"マルチタスク（非アクティブ時も再生）", prefs.multi);
    auto cache = sub(opt, L"キャッシュ容量");
    for (int i = 0; i < size(sizes); i++)
        add(cache, Cache + i, to_wstring(sizes[i]) + L" MiB", prefs.cacheMB == sizes[i]);
    sep(cache);
    add(cache, ClearCache, L"再生中の作品以外を解放");
    auto help = sub(b, L"ヘルプ(&H)");
    add(help, Help, L"操作ガイド…\tF1");
    add(help, About, L"バージョン情報…");
    add(b, 'L', autoLoop ? L"● 自動ループ ON" : L"○ 自動ループ OFF");
    theme::styleMenu(b);
    return b;
}
void refresh(HWND w)
{
    if (w != settingsOwner)
        return;
    auto old = bar;
    bar = build();
    SetMenu(w, full ? nullptr : bar);
    if (old)
        DestroyMenu(old);
    DrawMenuBar(w);
    InvalidateRect(w, nullptr, FALSE);
}
void toggleFull(HWND w)
{
    full = !full;
    if (full)
    {
        GetWindowPlacement(w, &normal);
        normalStyle = GetWindowLongPtrW(w, GWL_STYLE);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi);
        RECT r = mi.rcMonitor;
        ShowWindow(w, SW_RESTORE);
        SetMenu(w, nullptr);
        SetWindowLongPtrW(w, GWL_STYLE, (normalStyle & ~WS_OVERLAPPEDWINDOW) | WS_POPUP | WS_VISIBLE);
        SetWindowPos(w, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
    }
    else
    {
        SetWindowLongPtrW(w, GWL_STYLE, normalStyle | WS_VISIBLE);
        SetMenu(w, bar);
        SetWindowPlacement(w, &normal);
        SetWindowPos(w, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    }
}

struct Dialog
{
    wstring title, text;
    bool edit;
};
INT_PTR CALLBACK dialogProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (auto result = theme::dialog(w, msg, wp, lp))
        return result;
    if (msg == WM_INITDIALOG)
    {
        auto &d = *reinterpret_cast<Dialog *>(lp);
        SetWindowTextW(w, d.title.c_str());
        SendDlgItemMessageW(w, 1001, EM_SETLIMITTEXT, d.edit ? 512 : 131072, 0);
        SetDlgItemTextW(w, 1001, d.text.c_str());
        SetWindowLongPtrW(w, DWLP_USER, d.edit);
        if (!d.edit)
        {
            SetFocus(GetDlgItem(w, 1001));
            SendDlgItemMessageW(w, 1001, EM_SETSEL, 0, 0);
            return FALSE;
        }
        return TRUE;
    }
    if (msg == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL))
    {
        if (LOWORD(wp) == IDOK && GetWindowLongPtrW(w, DWLP_USER))
        {
            wchar_t line[513]{};
            GetDlgItemTextW(w, 1001, line, 513);
            if (!prefs.parse(line))
            {
                MessageBoxW(
                    w, L"-R、-en、-Y95 のように英字1～2文字、または英字1文字と数値（0～32767）を指定してください。",
                    L"起動オプション", MB_ICONWARNING);
                return TRUE;
            }
        }
        EndDialog(w, LOWORD(wp));
        return TRUE;
    }
    return FALSE;
}
bool show(HWND w, wstring title, wstring text, bool edit = false)
{
    Dialog d{move(title), move(text), edit};
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(edit ? 102 : 103), w, dialogProc, LPARAM(&d)) ==
           IDOK;
}
void trim(size_t target)
{
    for (auto i = cache.end(); i != cache.begin() && total > target;)
    {
        --i;
        if (current && &current->b == &i->second)
            continue;
        total -= i->second.size();
        i = cache.erase(i);
    }
}
void focus(HWND w)
{
    bool block = !prefs.multi && GetForegroundWindow() != w;
    if (block != inactive)
    {
        inactive = block;
        sound.pause(paused || inactive);
        lastTick = PlaybackClock::now();
    }
}
void command(HWND w, UINT id)
{
    if (id >= List)
    {
        if (id - List < items.size())
            load(w, id - List);
        return;
    }
    if (id >= Recent && id < Recent + history.size())
    {
        Path file = history[id - Recent];
        openPath(w, file);
        return;
    }
    if (id >= Speed && id < Speed + size(speeds))
    {
        if (prefs.speed != speeds[id - Speed])
        {
            prefs.speed = speeds[id - Speed];
            if (current)
                load(w, selected);
        }
    }
    if (id >= Zoom && id < Zoom + size(zooms))
    {
        prefs.zoom = zooms[id - Zoom];
        prefs.stretch = false;
        if (!full)
        {
            if (IsZoomed(w))
                ShowWindow(w, SW_RESTORE);
            UINT dpi = GetDpiForWindow(w);
            RECT r{0, 0, MulDiv(640 * prefs.zoom, dpi, 9600), MulDiv(400 * prefs.zoom, dpi, 9600)};
            AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, TRUE, 0, dpi);
            SetWindowPos(w, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
        }
    }
    if (id >= Cache && id < Cache + size(sizes))
    {
        prefs.cacheMB = sizes[id - Cache];
        cacheBudget = size_t(prefs.cacheMB) << 20;
        trim(cacheBudget);
    }
    if (id >= Volume && id <= Volume + 10)
    {
        prefs.volume = (id - Volume) * 10;
        prefs.mute = false;
        updateVolume();
    }
    switch (id)
    {
    case Open:
        openFile(w);
        return;
    case Quit:
        SendMessageW(w, WM_CLOSE, 0, 0);
        return;
    case Play:
        if (!current || current->finished)
        {
            if (selected < items.size())
                load(w, selected);
        }
        else if (paused)
            SendMessageW(w, WM_COMMAND, 'P', 0);
        return;
    case Stop:
        KillTimer(w, 1);
        sound.stop();
        current.reset();
        paused = false;
        stopped = true;
        SetWindowTextW(w, L"NeoMASL  |  停止中");
        break;
    case Stretch:
        prefs.stretch = !prefs.stretch;
        break;
    case Smooth:
        prefs.smooth = !prefs.smooth;
        break;
    case Aspect:
        prefs.aspect = !prefs.aspect;
        break;
    case Full:
        toggleFull(w);
        break;
    case Skip:
        prefs.skip = !prefs.skip;
        break;
    case Multi:
        prefs.multi = !prefs.multi;
        focus(w);
        break;
    case ThemeSystem:
    case ThemeLight:
    case ThemeDark:
        theme::mode = int(id) - ThemeSystem;
        theme::title(w);
        break;
    case Debug:
        prefs.debug = !prefs.debug;
        break;
    case Mute:
        prefs.mute = !prefs.mute;
        updateVolume();
        break;
    case ClearCache:
        trim(0);
        break;
    case ClearHistory:
        history.clear();
        break;
    case LegacyMms:
        prefs.legacyMms = !prefs.legacyMms;
        if (current && current->mms)
            load(w, selected);
        break;
    case LegacyMsl:
        prefs.legacyMsl = !prefs.legacyMsl;
        if (current && !current->mms)
            load(w, selected);
        break;
    case ShowIntro:
        prefs.showIntro = !prefs.showIntro;
        if (current && current->intro && !prefs.showIntro)
            load(w, selected);
        break;
    case Args:
        if (show(w, L"起動オプション", prefs.arguments, true) && current)
            load(w, selected);
        break;
    case Info:
        if (current && selected < items.size())
        {
            auto &m = *current;
            wostringstream s;
            s << items[selected].name << L"\r\n"
              << items[selected].file.wstring() << L"\r\n\r\n形式　" << (m.mms ? L"MMS" : L"MSL") << L"\r\nサイズ　"
              << m.b.size() << L" バイト" << L"\r\nシナリオ　" << m.script.size() << L" バイト\r\n時計　" << m.hz
              << L" Hz" << L"\r\n画像　" << m.images.size() << L" 枚\r\n音源　" << m.sounds.size() << L"\r\n発音回数　"
              << m.pcmStarts << L"\r\nキャッシュ　" << total << L" バイト" << L"\r\n起動オプション　"
              << prefs.arguments;
            show(w, L"作品情報", s.str());
        }
        break;
    case Script:
        if (current)
        {
            auto s = reinterpret_cast<const char *>(current->b.data() + 10);
            int n = int(current->script.size());
            wstring text(MultiByteToWideChar(932, 0, s, n, nullptr, 0), 0);
            MultiByteToWideChar(932, 0, s, n, text.data(), int(text.size()));
            replace(text.begin(), text.end(), L'\0', L' ');
            show(w, L"シナリオ（読み取り専用）", move(text));
        }
        break;
    case About:
        show(w, L"バージョン情報",
             L"NeoMASL  1.1  (x64)\r\nC++20 / Visual Studio 2026\r\n\r\nM-WinMASL 互換プレイヤー\r\n原作 "
             L"M-MASL　KUNI-soft / TDU\r\n原作 M-WinMASL　shimarin");
        break;
    case Help:
        show(w, L"NeoMASL  |  操作ガイド",
             L"ファイルを開く\r\nO またはドロップで開きます。複数のファイルはまとめてドロップし、再生リストか ← → "
             L"で切り替えます。\r\n\r\n"
             L"再生と操作\r\nP で一時停止と再開、R "
             L"で最初から再生。停止後は「ファイル」の「再生」で再スタートします。作品内の選択は "
             L"Space、Enter、数字などを使います。\r\n\r\n"
             L"自動ループ　L\r\nON は作品内の繰り返し待ちを自動で進めます。OFF "
             L"では入力を待ちます。音源自体の反復や作品の無条件ループは別です。\r\n\r\n"
             L"表示・音声\r\n再生画面のダブルクリックまたは F11 で全画面を切り替えます。Esc "
             L"は全画面解除、通常時は終了です。Ctrl+M "
             L"でミュート。速度を変えると音程も変わります。\r\n\r\n"
             L"設定\r\nスキップを切ると遅延時も途中の描画を優先します。マルチタスクを切ると非アクティブ時に休止します。"
             L"デバッグ表示は現在の命令位置、時計、発音と画像の読み飛ばし件数を表示します。\r\n\r\n"
             L"標準ではすぐに再生します。起動コメントを表示した場合は Space で閉じます。MSL と MMS "
             L"は形式ごとに互換方式を選べます。切り替えると対象の作品を先頭から再生します。\r\n\r\n"
             L"起動オプション\r\n例　-en、RAIN の -R、XDAY の -Y95 -M9 "
             L"-D1。作品により意味が異なります。不要になったら空欄にしてください。\r\n\r\n"
             L"設定と最近の10件は EXE と同じ場所の NeoMASL.ini に保存します。");
        break;
    }
    refresh(w);
    settings(true);
}
} // namespace ui
