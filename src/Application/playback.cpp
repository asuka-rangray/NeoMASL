#include "playback.h"
#include "../Window/player_menu.h"
#include "../Scenario/play_options.h"
#include "../Audio/audio.h"
#include <commdlg.h>

using namespace std;

Path root;
vector<Entry> items;
unique_ptr<Movie> current;
vector<DWORD> pixels(640 * 400);
size_t selected;
bool paused;
bool autoLoop = true;

PlaybackClock::time_point lastTick;
double fractionalTicks = 0;
Path folder;
void load(HWND w, size_t i)
{
    KillTimer(w, 1);
    sound.stop();
    current.reset();
    selected = i;
    try
    {
        current = make_unique<Movie>(readPlaylistMovie(items, i));
        const auto &e = items.at(i);
        if (current->paletteOnly &&
            MessageBoxW(w, L"この作品は画面全体が激しく点滅する可能性があります。再生しますか？", L"点滅の警告",
                        MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES)
        {
            current.reset();
            InvalidateRect(w, nullptr, FALSE);
            return;
        }
        ui::stopped = false;
        ui::remember(e.file);
        current->autoLoop = autoLoop;
        current->prepareAudio();

        current->intro = (current->kit || current->mm11) && prefs.showIntro && current->header.seconds != 0;
        if (!current->intro)
            current->beginPlayback();
        paused = false;
        if (ui::inactive)
            sound.pause(true);
        ui::refresh(w);
        SetWindowTextW(w, (wstring(current->titlePrefix()) + e.name + L"   (" + to_wstring(i + 1) + L"/" +
                           to_wstring(items.size()) + L")")
                              .c_str());
        InvalidateRect(w, nullptr, FALSE);
        UpdateWindow(w);
        lastTick = PlaybackClock::now();
        fractionalTicks = 0;
        SetTimer(w, 1, USER_TIMER_MINIMUM, nullptr);
    }
    catch (...)
    {
        current.reset();
        MessageBoxW(w, L"未対応の形式、またはデータが破損しています。", L"NeoMASL", MB_ICONWARNING);
    }
    InvalidateRect(w, nullptr, FALSE);
}
void openPath(HWND w, const Path &path)
{
    try
    {
        auto v = entries(path);
        if (v.empty())
            throw "empty";
        items = move(v);
        load(w, 0);
    }
    catch (...)
    {
        MessageBoxW(w, L"MSL / MMS が見つかりません。書庫の場合は x64 版 7z.dll も確認してください。", L"NeoMASL",
                    MB_ICONWARNING);
    }
}
void openFile(HWND w)
{
    wchar_t path[32768]{};
    OPENFILENAMEW o{sizeof o};
    o.hwndOwner = w;
    o.lpstrFile = path;
    o.nMaxFile = 32768;
    o.lpstrFilter = L"NeoMASL (*.msl, *.mms, *.lzh, *.zip, *.7z)\0*.msl;*.mms;*.lzh;*.zip;*.7z\0\0";
    o.lpstrInitialDir = folder.c_str();
    o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o))
        return;
    openPath(w, path);
}
