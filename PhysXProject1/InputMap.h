#pragma once

#include <windows.h>
#include <string>

// Everything the user is allowed to rebind in the Options dialog.
enum class Action
{
    OrbitCamera,    // held
    PanCamera,      // held
    GrabSand,       // held
    FlingSand,      // pressed
    ResetGrains,    // pressed
    Quit,           // pressed
    Count
};

enum class BindKind : unsigned char { None, Mouse, Key };

// Stable values: they are written to the settings file.
enum class MouseButton : unsigned char { Left = 0, Middle = 1, Right = 2, X1 = 3, X2 = 4 };

// Stores the scan code (physical key position), not the virtual-key code, so a
// binding survives a keyboard-layout change. Names are resolved for display only.
struct Binding
{
    BindKind kind = BindKind::None;
    MouseButton button = MouseButton::Left;   // meaningful when kind == Mouse
    UINT scanCode = 0;                        // meaningful when kind == Key
    bool extended = false;                    // right Ctrl/Alt, arrows, numpad Enter

    bool Equals(const Binding& other) const;
};

class InputMap
{
public:
    InputMap() { RestoreDefaults(); }

    void RestoreDefaults();

    const Binding& Get(Action a) const { return m_bindings[static_cast<size_t>(a)]; }

    // Also clears the binding from any other action.
    void Set(Action a, const Binding& b);

    bool FindMouse(MouseButton b, Action& out) const;
    bool FindKey(UINT scanCode, bool extended, Action& out) const;

    float lookSensitivity = 0.008f;   // radians per pixel
    bool invertY = false;

    bool Save(const wchar_t* path) const;
    bool Load(const wchar_t* path);

private:
    Binding m_bindings[static_cast<size_t>(Action::Count)];
};

const wchar_t* ActionLabel(Action a);

// Layout-aware: "Right Mouse", "Space", "R".
std::wstring BindingLabel(const Binding& b);

Binding BindingFromKeyMessage(LPARAM lParam);

// Settings file path, alongside the .exe.
std::wstring SettingsPath();

// int rather than SandScale, to keep the PhysX includes out of this header.
int LoadScaleSetting(const wchar_t* path, int fallback);
bool SaveScaleSetting(const wchar_t* path, int value);
