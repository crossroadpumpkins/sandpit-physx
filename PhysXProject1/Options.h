#pragma once

#include <windows.h>

class InputMap;

bool ShowOptionsDialog(HINSTANCE hInst, HWND parent, InputMap& map, int& scaleIndex);
