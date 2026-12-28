#pragma once
#include "../Application/core.h"

namespace ui
{
enum
{
    Play = 102,
    Stop = 103,
    Quit = 104,
    Stretch = 200,
    Skip,
    Debug,
    Multi,
    Help = 300,
    About,
    Full,
    Aspect,
    Smooth,
    Mute,
    Args,
    Info,
    Script,
    ClearHistory,
    ClearCache,
    LegacyMsl,
    ShowIntro,
    LegacyMms,
    ThemeSystem, ThemeLight, ThemeDark,
    Open = 100,
    Recent = 1000,
    Speed = 1020,
    Volume = 1040,
    Zoom = 1070,
    Cache = 1090,
    List = 2000
};

extern bool full, stopped, inactive;
extern WINDOWPLACEMENT normal;
extern HMENU bar;
void settings(bool save);
void remember(Path);
HMENU build();
void refresh(HWND);
void toggleFull(HWND);
void command(HWND, UINT);
} // namespace ui
