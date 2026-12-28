#pragma once
#include "../Application/core.h"

extern HWND settingsOwner;
extern Path settingsFile;
void saveWindowSettings(HWND, const WINDOWPLACEMENT * = nullptr);
void showPlayerWindow(HWND);
