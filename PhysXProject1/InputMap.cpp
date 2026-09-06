#include "framework.h"
#include "InputMap.h"

#include <cstdio>
#include <cwchar>

namespace
{
    constexpr size_t kActionCount = static_cast<size_t>(Action::Count);

    // Persisted in the .ini; do not rename.
    constexpr const wchar_t* kSection = L"Input";

    const wchar_t* ActionKey(Action a)
    {
        switch (a)
        {
        case Action::OrbitCamera: return L"OrbitCamera";
        case Action::PanCamera:   return L"PanCamera";
        case Action::GrabSand:    return L"GrabSand";
        case Action::FlingSand:   return L"FlingSand";
        case Action::ResetGrains: return L"ResetGrains";
        case Action::Quit:        return L"Quit";
        default:                  return L"Unknown";
        }
    }

    Binding MouseBind(MouseButton b)
    {
        Binding v;
        v.kind = BindKind::Mouse;
        v.button = b;
        return v;
    }

    // Resolve the key's position under the current layout, then store position.
    Binding KeyBind(UINT virtualKey)
    {
        Binding v;
        v.kind = BindKind::Key;
        v.scanCode = MapVirtualKeyW(virtualKey, MAPVK_VK_TO_VSC);
        v.extended = false;
        return v;
    }
}

bool Binding::Equals(const Binding& other) const
{
    if (kind != other.kind)
        return false;
    if (kind == BindKind::Mouse)
        return button == other.button;
    if (kind == BindKind::Key)
        return scanCode == other.scanCode && extended == other.extended;
    return true;    // two None bindings
}

void InputMap::RestoreDefaults()
{
    m_bindings[static_cast<size_t>(Action::OrbitCamera)] = MouseBind(MouseButton::Right);
    m_bindings[static_cast<size_t>(Action::PanCamera)]   = MouseBind(MouseButton::Middle);
    m_bindings[static_cast<size_t>(Action::GrabSand)]    = MouseBind(MouseButton::Left);
    m_bindings[static_cast<size_t>(Action::FlingSand)]   = KeyBind(VK_SPACE);
    m_bindings[static_cast<size_t>(Action::ResetGrains)] = KeyBind('R');
    m_bindings[static_cast<size_t>(Action::Quit)]        = KeyBind(VK_ESCAPE);

    lookSensitivity = 0.008f;
    invertY = false;
}

void InputMap::Set(Action a, const Binding& b)
{
    // Steal the input from whoever else owned it, so a press is never ambiguous.
    if (b.kind != BindKind::None)
    {
        for (size_t i = 0; i < kActionCount; ++i)
        {
            if (i != static_cast<size_t>(a) && m_bindings[i].Equals(b))
                m_bindings[i] = Binding{};
        }
    }
    m_bindings[static_cast<size_t>(a)] = b;
}

bool InputMap::FindMouse(MouseButton b, Action& out) const
{
    for (size_t i = 0; i < kActionCount; ++i)
    {
        if (m_bindings[i].kind == BindKind::Mouse && m_bindings[i].button == b)
        {
            out = static_cast<Action>(i);
            return true;
        }
    }
    return false;
}

bool InputMap::FindKey(UINT scanCode, bool extended, Action& out) const
{
    for (size_t i = 0; i < kActionCount; ++i)
    {
        const Binding& v = m_bindings[i];
        if (v.kind == BindKind::Key && v.scanCode == scanCode && v.extended == extended)
        {
            out = static_cast<Action>(i);
            return true;
        }
    }
    return false;
}

bool InputMap::Save(const wchar_t* path) const
{
    bool ok = true;
    for (size_t i = 0; i < kActionCount; ++i)
    {
        const Binding& v = m_bindings[i];
        wchar_t value[64]{};

        if (v.kind == BindKind::Mouse)
            swprintf_s(value, L"mouse:%u", static_cast<unsigned>(v.button));
        else if (v.kind == BindKind::Key)
            swprintf_s(value, L"key:%u:%u", v.scanCode, v.extended ? 1u : 0u);
        else
            swprintf_s(value, L"none");

        ok &= WritePrivateProfileStringW(kSection, ActionKey(static_cast<Action>(i)),
                                         value, path) != FALSE;
    }

    wchar_t num[64]{};
    swprintf_s(num, L"%.5f", lookSensitivity);
    ok &= WritePrivateProfileStringW(kSection, L"LookSensitivity", num, path) != FALSE;
    ok &= WritePrivateProfileStringW(kSection, L"InvertY", invertY ? L"1" : L"0", path) != FALSE;
    return ok;
}

bool InputMap::Load(const wchar_t* path)
{
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
        return false;

    for (size_t i = 0; i < kActionCount; ++i)
    {
        wchar_t value[64]{};
        GetPrivateProfileStringW(kSection, ActionKey(static_cast<Action>(i)),
                                 L"", value, ARRAYSIZE(value), path);
        if (value[0] == L'\0')
            continue;   // absent key: keep the default already in place

        Binding v;
        unsigned a = 0, b = 0;
        if (swscanf_s(value, L"mouse:%u", &a) == 1 && a <= static_cast<unsigned>(MouseButton::X2))
        {
            v.kind = BindKind::Mouse;
            v.button = static_cast<MouseButton>(a);
        }
        else if (swscanf_s(value, L"key:%u:%u", &a, &b) == 2 && a != 0)
        {
            v.kind = BindKind::Key;
            v.scanCode = a;
            v.extended = (b != 0);
        }
        m_bindings[i] = v;   // an unparsable line leaves the action unbound
    }

    wchar_t num[64]{};
    GetPrivateProfileStringW(kSection, L"LookSensitivity", L"", num, ARRAYSIZE(num), path);
    if (num[0] != L'\0')
    {
        const float parsed = static_cast<float>(_wtof(num));
        if (parsed > 0.0001f && parsed < 0.2f)
            lookSensitivity = parsed;
    }
    invertY = GetPrivateProfileIntW(kSection, L"InvertY", 0, path) != 0;
    return true;
}

const wchar_t* ActionLabel(Action a)
{
    switch (a)
    {
    case Action::OrbitCamera: return L"Orbit camera (hold)";
    case Action::PanCamera:   return L"Pan camera (hold)";
    case Action::GrabSand:    return L"Grab sand (hold)";
    case Action::FlingSand:   return L"Fling held sand";
    case Action::ResetGrains: return L"Reset the pit";
    case Action::Quit:        return L"Quit";
    default:                  return L"Unknown";
    }
}

std::wstring BindingLabel(const Binding& b)
{
    if (b.kind == BindKind::Mouse)
    {
        switch (b.button)
        {
        case MouseButton::Left:   return L"Left Mouse";
        case MouseButton::Middle: return L"Middle Mouse";
        case MouseButton::Right:  return L"Right Mouse";
        case MouseButton::X1:     return L"Mouse 4";
        case MouseButton::X2:     return L"Mouse 5";
        default:                  return L"Mouse";
        }
    }

    if (b.kind == BindKind::Key)
    {
        // Same lParam shape as a key message: scan code in bits 16-23, extended in bit 24.
        LONG lParam = static_cast<LONG>(b.scanCode << 16);
        if (b.extended)
            lParam |= (1L << 24);

        wchar_t name[64]{};
        if (GetKeyNameTextW(lParam, name, ARRAYSIZE(name)) > 0)
            return name;

        wchar_t fallback[32]{};
        swprintf_s(fallback, L"Scan %u", b.scanCode);
        return fallback;
    }

    return L"(unbound)";
}

Binding BindingFromKeyMessage(LPARAM lParam)
{
    Binding v;
    v.kind = BindKind::Key;
    v.scanCode = static_cast<UINT>((lParam >> 16) & 0xFF);
    v.extended = ((lParam >> 24) & 1) != 0;
    return v;
}

int LoadScaleSetting(const wchar_t* path, int fallback)
{
    const int value = GetPrivateProfileIntW(L"World", L"SandScale", fallback, path);
    return (value < 0 || value > 2) ? fallback : value;
}

bool SaveScaleSetting(const wchar_t* path, int value)
{
    wchar_t text[16]{};
    swprintf_s(text, L"%d", value);
    return WritePrivateProfileStringW(L"World", L"SandScale", text, path) != FALSE;
}

std::wstring SettingsPath()
{
    wchar_t exe[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    if (len == 0 || len == ARRAYSIZE(exe))
        return L".\\PhysXProject1.ini";

    std::wstring path(exe, len);
    const size_t slash = path.find_last_of(L'\\');
    if (slash != std::wstring::npos)
        path.resize(slash + 1);
    else
        path.clear();

    path += L"PhysXProject1.ini";
    return path;
}
