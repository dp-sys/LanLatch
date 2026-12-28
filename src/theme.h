#pragma once

#include <windows.h>

namespace theme {
void initialize();
void shutdown();
HBRUSH background();
void window(HWND hwnd);
void control(HWND hwnd);
void folderPath(HWND hwnd);
LRESULT colors(UINT message, WPARAM wparam, LPARAM lparam);
void drawComboItem(const DRAWITEMSTRUCT& item);
void measureCombo(MEASUREITEMSTRUCT& item, UINT dpi);
bool warnAnonymousWrite(HWND owner);
}
