#include "window.h"
#include "../Archive/volumes.h"
#include "../Application/playback.h"
#include "player_menu.h"
#include "theme.h"
#include "window_settings.h"
#include "../Audio/player_volume.h"
#include "../Scenario/play_options.h"
#include "../Audio/audio.h"
#include <shellapi.h>
#include <cmath>
#include <sstream>

using namespace std;

LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM key, LPARAM lp)
{
    switch (msg)
    {
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
        if (theme::dark != theme::useDark())
        {
            theme::title(w);
            ui::refresh(w);
        }
        break;
    case WM_DRAWITEM:
    case WM_MEASUREITEM:
    case WM_MENUCHAR:
        if (theme::dark)
            if (auto result = theme::menuMessage(w, msg, key, lp))
                return result;
        break;
    case WM_ACTIVATEAPP:
        if (w == settingsOwner && !prefs.multi)
        {
            ui::inactive = !key;
            lastTick = PlaybackClock::now();
            sound.pause(paused || ui::inactive);
        }
        return 0;
    case WM_LBUTTONDBLCLK:
        ui::command(w, ui::Full);
        return 0;
    case WM_SYSKEYDOWN:
        if (key == VK_RETURN && (lp & (1L << 29)))
        {
            if (!(lp & (1L << 30)))
                ui::command(w, ui::Full);
            return 0;
        }
        break;
    case WM_DROPFILES: {
        HDROP drop = reinterpret_cast<HDROP>(key);
        vector<Entry> playlist;
        UINT count = DragQueryFileW(drop, UINT_MAX, nullptr, 0);
        for (UINT i = 0; i < count; ++i)
        {
            try
            {
                UINT len = DragQueryFileW(drop, i, nullptr, 0);
                vector<wchar_t> path(len + 1);
                if (!DragQueryFileW(drop, i, path.data(), len + 1))
                    continue;
                if (!fs::is_regular_file(path.data()))
                    continue;
                auto files = entries(path.data());
                for (auto &entry : files)
                {
                    if (!entry.volumes.empty() && any_of(playlist.begin(), playlist.end(), [&](const auto &other) {
                            return volumes::same(entry, other);
                        }))
                        continue;
                    playlist.push_back(move(entry));
                }
            }
            catch (...)
            {
                continue;
            }
        }
        DragFinish(drop);
        if (playlist.empty())
            MessageBoxW(w, L"再生できる MSL / MMS を見つけられませんでした。", L"NeoMASL", MB_ICONWARNING);
        else
        {
            for (auto &entry : playlist)
                ui::remember(entry.file);
            items = move(playlist);
            load(w, 0);
        }
        return 0;
    }
    case WM_DPICHANGED: {
        auto r = reinterpret_cast<RECT *>(lp);
        SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(w, nullptr, FALSE);
        return 0;
    }
    case WM_KILLFOCUS:
    case WM_KEYUP:
        if (current)
        {
            if (msg == WM_KILLFOCUS)
            {
                current->heldKeys.fill(false);
                current->pendingJumpKey = 0;
                current->anyKey = false;
            }
            else if (key < 256)
                current->heldKeys[key] = false;
        }
        if (current && (msg == WM_KILLFOCUS || key == VK_BACK))
            current->backDown = false;
        if (current && (msg == WM_KILLFOCUS || key == VK_RETURN))
            current->returnDown = false;
        if (current && (msg == WM_KILLFOCUS || key == VK_SPACE))
            current->spaceDown = false;
        return 0;
    case WM_COMMAND:
        key = LOWORD(key);
        if (key != 'L' && key != 'P' && key != 'R' && key != VK_LEFT && key != VK_RIGHT)
        {
            ui::command(w, UINT(key));
            return 0;
        }
        [[fallthrough]];
    case WM_KEYDOWN:
        if (msg == WM_KEYDOWN && current && current->intro && key != VK_ESCAPE && key != VK_F11 && key != VK_LEFT &&
            key != VK_RIGHT && key != VK_F1 && !(GetKeyState(VK_CONTROL) & 0x8000))
        {
            if (!(lp & (1L << 30)))
            {
                try
                {
                    current->beginPlayback();
                }
                catch (...)
                {
                    sound.stop();
                    current->finished = true;
                    SetWindowTextW(w, L"NeoMASL | 再生開始エラー");
                    return 0;
                }
                if (selected < items.size())
                    SetWindowTextW(w, (wstring(current->titlePrefix()) + items[selected].name).c_str());
                lastTick = PlaybackClock::now();
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        }
        if (msg == WM_KEYDOWN && current && (current->kit || current->mm11) && key >= VK_F1 && key <= VK_F24 &&
            current->header.functionKeys[key - VK_F1])
        {
            current->heldKeys[key] = true;
            current->anyKey = true;
            return 0;
        }
        if (msg == WM_KEYDOWN && (key == VK_F1 || key == VK_F11 || (key == VK_ESCAPE && ui::full) ||
                                  (key == 'M' && (GetKeyState(VK_CONTROL) & 0x8000))))
        {
            if (!(lp & (1L << 30)))
                ui::command(w, key == VK_F1 ? ui::Help : key == 'M' ? ui::Mute : ui::Full);
            return 0;
        }
        if (current && msg == WM_KEYDOWN && key < 256)
            current->heldKeys[key] = true;
        if (key == 'L')
        {
            if (msg == WM_KEYDOWN && (lp & (1L << 30)))
                return 0;
            autoLoop = !autoLoop;
            if (current)
                current->autoLoop = autoLoop;
            ui::refresh(w);
            ui::settings(true);
            return 0;
        }
        if (key == 'O')
            openFile(w);
        if (key == VK_ESCAPE)
        {
            DestroyWindow(w);
            return 0;
        }
        if (!current && items.empty())
            return 0;
        if (key == 'R')
            load(w, selected);
        if (key == VK_RIGHT)
            load(w, (selected + 1) % items.size());
        if (key == VK_LEFT)
            load(w, (selected + items.size() - 1) % items.size());
        if (msg == WM_KEYDOWN && current && current->waitingKey && !(lp & (1L << 30)))
            current->pressWaitingKey(key);
        if (key == VK_BACK && current)
            current->backDown = true;
        if (key == VK_RETURN && current)
            current->returnDown = true;
        if (key == VK_SPACE && current)
            current->spaceDown = true;
        if (key == 'P' && current && !(msg == WM_KEYDOWN && (lp & (1L << 30))))
        {
            paused = !paused;
            lastTick = PlaybackClock::now();
            sound.pause(paused || ui::inactive);
            ui::refresh(w);
        }
        return 0;
    case WM_TIMER:
        if (w == settingsOwner && sessionPending > 0)
            sessionPending = updateVolume() ? 0 : sessionPending - 1;
        if (current && !paused && !ui::inactive && !current->finished)
        {
            try
            {
                auto previousTitle = current->titlePrefix();
                int before = current->skipped;
                auto now = PlaybackClock::now();
                if (current->intro)
                {
                    auto &seconds = current->header.seconds;
                    if (seconds > 0)
                    {
                        seconds -= chrono::duration<double>(now - lastTick).count();
                        if (seconds <= 0)
                        {
                            current->beginPlayback();
                            if (selected < items.size())
                                SetWindowTextW(w, (wstring(current->titlePrefix()) + items[selected].name).c_str());
                        }
                        InvalidateRect(w, nullptr, FALSE);
                    }
                    lastTick = now;
                    return 0;
                }
                fractionalTicks += chrono::duration<double>(now - lastTick).count() * (prefs.speed / 100.0) *
                                   (current->mms ? 1000.0 : current->hz);
                lastTick = now;
                if (current->mms)
                {
                    // Catch up at actual scenario deadlines, including short equality polls.
                    // Do not present intermediate work surfaces while waiting for disp.
                    auto prior = current->presentations + current->paletteUpdates;
                    for (int i = 0; i < (prefs.skip ? 32 : 1) && !current->finished; ++i)
                    {
                        auto delta = current->nextMmsDelay();
                        if (fractionalTicks < delta)
                            break;
                        fractionalTicks -= delta;
                        current->stepAt(current->nowMs + delta, true, uint64_t(fractionalTicks));
                    }
                    if (prior == current->presentations + current->paletteUpdates &&
                        previousTitle == current->titlePrefix())
                        return 0;
                }
                else
                {
                    if (fractionalTicks < 1)
                        return 0;
                    fractionalTicks = current->syncPhase(fractionalTicks);
                    // Retain elapsed time across delayed WM_TIMER deliveries, with bounded work per message.
                    for (int i = 0; i < (prefs.skip ? 12 : 1) && fractionalTicks >= 1 && !current->finished; ++i)
                    {
                        fractionalTicks -= 1;
                        const auto priorHz = current->hz;
                        current->step(true);
                        if (current->hz != priorHz)
                            fractionalTicks *= current->hz / priorHz;
                        if (current->frameYield)
                            break;
                    }
                }
                if (previousTitle != current->titlePrefix() && selected < items.size())
                    SetWindowTextW(w, (wstring(current->titlePrefix()) + items[selected].name).c_str());
                if (before != current->skipped)
                    SetWindowTextW(w, L"NeoMASL | 復号できない画像をスキップしました");
            }
            catch (...)
            {
                sound.stop();
                current->finished = true;
                SetWindowTextW(w, L"NeoMASL | 画像の復号エラー");
            }
            InvalidateRect(w, nullptr, FALSE);
            if (current->frameYield)
                UpdateWindow(w);
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC target = BeginPaint(w, &ps);
        RECT r;
        GetClientRect(w, &r);
        if (!r.right || !r.bottom)
        {
            EndPaint(w, &ps);
            return 0;
        }
        HDC dc = CreateCompatibleDC(target);
        HBITMAP buffer = CreateCompatibleBitmap(target, r.right, r.bottom);
        if (!dc || !buffer)
        {
            if (dc)
                DeleteDC(dc);
            if (buffer)
                DeleteObject(buffer);
            EndPaint(w, &ps);
            return 0;
        }
        auto saved = SelectObject(dc, buffer);
        FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
        if (current && current->intro)
        {
            SetTextColor(dc, RGB(230, 235, 245));
            SetBkMode(dc, TRANSPARENT);
            RECT body = r;
            int margin = MulDiv(16, GetDpiForWindow(w), 96);
            InflateRect(&body, -margin, -margin);
            body.bottom = max<LONG>(body.top, body.bottom - 2 * margin);
            DrawTextW(dc, current->header.comment.c_str(), -1, &body, DT_WORDBREAK | DT_NOPREFIX | DT_EXPANDTABS);
            body.top = body.bottom;
            body.bottom = r.bottom;
            wstring hint = L"キーを押すと再生します";
            if (current->header.seconds > 0)
                hint += L"  （あと " + to_wstring(int(ceil(current->header.seconds))) + L" 秒）";
            DrawTextW(dc, hint.c_str(), -1, &body, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        else if (current)
        {
            current->render(pixels);
            BITMAPINFO info{};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), 640, -400, 1, 32, BI_RGB};
            int x = prefs.aspect ? min(r.right, r.bottom * 8 / 5) : r.right;
            int y = prefs.aspect ? x * 5 / 8 : r.bottom;
            if (!prefs.stretch)
            {
                x = MulDiv(640 * prefs.zoom, GetDpiForWindow(w), 9600);
                y = x * 5 / 8;
            }
            SetStretchBltMode(dc, prefs.smooth ? HALFTONE : COLORONCOLOR);
            if (prefs.smooth)
                SetBrushOrgEx(dc, 0, 0, nullptr);
            StretchDIBits(dc, (r.right - x) / 2, (r.bottom - y) / 2, x, y, 0, 0, 640, 400, pixels.data(), &info,
                          DIB_RGB_COLORS, SRCCOPY);
        }
        else
        {
            SetTextColor(dc, RGB(220, 225, 234));
            SetBkMode(dc, TRANSPARENT);
            HFONT font = CreateFontW(-MulDiv(16, GetDpiForWindow(w), 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                     DEFAULT_PITCH, L"Yu Gothic UI");
            auto old = SelectObject(dc, font);
            DrawTextW(dc,
                      ui::stopped ? L"停止中　「ファイル」から再生、または R"
                                  : L"書庫または MSL / MMS をドロップするか、「開く」で選択してください",
                      -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, old);
            DeleteObject(font);
        }
        if (prefs.debug || ui::full)
        {
            wostringstream msg;
            msg << (autoLoop ? L" 自動ループ ON " : L" 自動ループ OFF ");
            if (paused)
                msg << L" 一時停止 ";
            if (prefs.debug && current)
                msg << L" PC " << current->pc << L"   " << current->hz << L" Hz   tick " << current->tick << L"   PCM "
                    << current->pcmStarts << L"   skip " << current->skipped << L" ";
            SetTextColor(dc, RGB(245, 255, 255));
            SetBkColor(dc, RGB(16, 30, 48));
            SetBkMode(dc, OPAQUE);
            auto line = msg.str();
            TextOutW(dc, 6, 6, line.c_str(), int(line.size()));
        }
        BitBlt(target, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, saved);
        DeleteObject(buffer);
        DeleteDC(dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_ENDSESSION:
        if (key && w == settingsOwner)
        {
            ui::settings(true);
            saveWindowSettings(w, ui::full ? &ui::normal : nullptr);
        }
        return 0;
    case WM_DESTROY:
        if (w == settingsOwner)
        {
            ui::settings(true);
            saveWindowSettings(w, ui::full ? &ui::normal : nullptr);
            if (ui::full && ui::bar)
                DestroyMenu(ui::bar);
            settingsOwner = nullptr;
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, msg, key, lp);
}
