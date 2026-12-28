#pragma once
#include "../Application/core.h"

namespace theme
{
inline int mode = 0;
inline bool dark = false;
bool useDark();
void title(HWND);
void styleMenu(HMENU);
LRESULT menuMessage(HWND, UINT, WPARAM, LPARAM);
INT_PTR dialog(HWND, UINT, WPARAM, LPARAM);
} // namespace theme
