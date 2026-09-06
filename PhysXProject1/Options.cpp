#include "framework.h"
#include "Options.h"
#include "InputMap.h"
#include "Resource.h"
#include "SandWorld.h"      // Added: SandScale and its per-level counts "-P.K."

#include <algorithm>
#include <cstdio>

namespace
{
    constexpr float kSensAtHundredPercent = 0.008f;
    constexpr int kMinPercent = 10;
    constexpr int kMaxPercent = 400;

    // Added: Options Scaling available
    constexpr int kScaleCount = 3;

    struct OptionsState
    {
        InputMap working;
        int scaleIndex = static_cast<int>(SandWorld::kDefaultScale);
        bool capturing = false;
        Action pending = Action::OrbitCamera;
        WNDPROC oldButtonProc = nullptr;
    };

    void UpdateScaleInfo(HWND hDlg, int scaleIndex)
    {
        const SandScaleSpec& spec = SandWorld::ScaleSpec(static_cast<SandScale>(scaleIndex));

        wchar_t text[160]{};
    }

    OptionsState* StateOf(HWND hDlg)
    {
        return reinterpret_cast<OptionsState*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
    }

    void FillList(HWND hDlg, const OptionsState* st, int keepSelection)
    {
        HWND list = GetDlgItem(hDlg, IDC_OPT_LIST);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LB_RESETCONTENT, 0, 0);

        for (size_t i = 0; i < static_cast<size_t>(Action::Count); ++i)
        {
            const Action a = static_cast<Action>(i);
            std::wstring row = ActionLabel(a);
            row += L"\t";
            row += BindingLabel(st->working.Get(a));
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row.c_str()));
        }

        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);

        const int count = static_cast<int>(Action::Count);
        SendMessageW(list, LB_SETCURSEL, std::clamp(keepSelection, 0, count - 1), 0);
    }

    void EndCapture(HWND hDlg, OptionsState* st)
    {
        if (!st->capturing)
            return;
        st->capturing = false;
        if (GetCapture() == GetDlgItem(hDlg, IDC_OPT_REBIND))
            ReleaseCapture();
        SetDlgItemTextW(hDlg, IDC_OPT_REBIND, L"&Rebind...");
        SetDlgItemTextW(hDlg, IDC_OPT_HINT,
                        L"Press a key or mouse button to rebind.");
    }

    void CommitBinding(HWND hDlg, OptionsState* st, const Binding& b)
    {
        st->working.Set(st->pending, b);
        const int sel = static_cast<int>(st->pending);
        EndCapture(hDlg, st);
        FillList(hDlg, st, sel);
    }

    // Subclassed while capturing: the dialog manager would otherwise eat Tab,
    // Enter and Space before we see them.
    LRESULT CALLBACK RebindButtonProc(HWND hBtn, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        HWND hDlg = GetParent(hBtn);
        OptionsState* st = StateOf(hDlg);
        if (!st)
            return DefWindowProcW(hBtn, msg, wParam, lParam);

        if (st->capturing)
        {
            switch (msg)
            {
            case WM_GETDLGCODE:
                return DLGC_WANTALLKEYS | DLGC_WANTCHARS | DLGC_WANTARROWS | DLGC_WANTTAB;

            case WM_KEYDOWN:
            case WM_SYSKEYDOWN:
                if (wParam == VK_ESCAPE)
                    EndCapture(hDlg, st);
                else
                    CommitBinding(hDlg, st, BindingFromKeyMessage(lParam));
                return 0;

            case WM_LBUTTONDOWN:
            {
                Binding b; b.kind = BindKind::Mouse; b.button = MouseButton::Left;
                CommitBinding(hDlg, st, b);
                return 0;
            }
            case WM_MBUTTONDOWN:
            {
                Binding b; b.kind = BindKind::Mouse; b.button = MouseButton::Middle;
                CommitBinding(hDlg, st, b);
                return 0;
            }
            case WM_RBUTTONDOWN:
            {
                Binding b; b.kind = BindKind::Mouse; b.button = MouseButton::Right;
                CommitBinding(hDlg, st, b);
                return 0;
            }
            case WM_XBUTTONDOWN:
            {
                Binding b; b.kind = BindKind::Mouse;
                b.button = (GET_XBUTTON_WPARAM(wParam) == XBUTTON1) ? MouseButton::X1
                                                                    : MouseButton::X2;
                CommitBinding(hDlg, st, b);
                return 0;
            }

            case WM_KILLFOCUS:
                EndCapture(hDlg, st);
                break;

            default:
                break;
            }
        }

        return CallWindowProcW(st->oldButtonProc, hBtn, msg, wParam, lParam);
    }

    void BeginCapture(HWND hDlg, OptionsState* st)
    {
        HWND list = GetDlgItem(hDlg, IDC_OPT_LIST);
        const LRESULT sel = SendMessageW(list, LB_GETCURSEL, 0, 0);
        if (sel == LB_ERR)
            return;

        st->pending = static_cast<Action>(sel);
        st->capturing = true;

        SetDlgItemTextW(hDlg, IDC_OPT_REBIND, L"Press input...");
        SetDlgItemTextW(hDlg, IDC_OPT_HINT,
                        L"Press any key or mouse button to bind. Esc cancels.");

        HWND btn = GetDlgItem(hDlg, IDC_OPT_REBIND);
        SetFocus(btn);
        SetCapture(btn);
    }

    void LoadSlidersFromMap(HWND hDlg, const OptionsState* st)
    {
        const int percent = static_cast<int>(
            (st->working.lookSensitivity / kSensAtHundredPercent) * 100.0f + 0.5f);
        SetDlgItemInt(hDlg, IDC_OPT_SENS, std::clamp(percent, kMinPercent, kMaxPercent), FALSE);
        CheckDlgButton(hDlg, IDC_OPT_INVERTY, st->working.invertY ? BST_CHECKED : BST_UNCHECKED);
    }

    void StoreSlidersIntoMap(HWND hDlg, OptionsState* st)
    {
        BOOL ok = FALSE;
        int percent = static_cast<int>(GetDlgItemInt(hDlg, IDC_OPT_SENS, &ok, FALSE));
        if (!ok)
            percent = 100;
        percent = std::clamp(percent, kMinPercent, kMaxPercent);

        st->working.lookSensitivity = kSensAtHundredPercent * (percent / 100.0f);
        st->working.invertY = IsDlgButtonChecked(hDlg, IDC_OPT_INVERTY) == BST_CHECKED;
    }

    INT_PTR CALLBACK OptionsProc(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message)
        {
        case WM_INITDIALOG:
        {
            OptionsState* st = reinterpret_cast<OptionsState*>(lParam);
            SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

            HWND list = GetDlgItem(hDlg, IDC_OPT_LIST);
            const int tabStop = 130; // Dialogue template units.
            SendMessageW(list, LB_SETTABSTOPS, 1, reinterpret_cast<LPARAM>(&tabStop));

            HWND btn = GetDlgItem(hDlg, IDC_OPT_REBIND);
            st->oldButtonProc = reinterpret_cast<WNDPROC>(
                SetWindowLongPtrW(btn, GWLP_WNDPROC,
                                  reinterpret_cast<LONG_PTR>(RebindButtonProc)));

            HWND combo = GetDlgItem(hDlg, IDC_OPT_SCALE);
            for (int i = 0; i < kScaleCount; ++i)
            {
                const SandScaleSpec& spec = SandWorld::ScaleSpec(static_cast<SandScale>(i));
                SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(spec.label));
            }
            SendMessageW(combo, CB_SETCURSEL, st->scaleIndex, 0);
            UpdateScaleInfo(hDlg, st->scaleIndex);

            FillList(hDlg, st, 0);
            LoadSlidersFromMap(hDlg, st);
            return TRUE;
        }

        case WM_COMMAND:
        {
            OptionsState* st = StateOf(hDlg);
            if (!st)
                break;

            switch (LOWORD(wParam))
            {
            case IDC_OPT_REBIND:
                if (!st->capturing)
                    BeginCapture(hDlg, st);
                return TRUE;

            case IDC_OPT_LIST:
                if (HIWORD(wParam) == LBN_DBLCLK && !st->capturing)
                    BeginCapture(hDlg, st);
                return TRUE;

            case IDC_OPT_SCALE:
                if (HIWORD(wParam) == CBN_SELCHANGE)
                {
                    const LRESULT sel = SendMessageW(GetDlgItem(hDlg, IDC_OPT_SCALE),
                                                     CB_GETCURSEL, 0, 0);
                    if (sel != CB_ERR)
                    {
                        st->scaleIndex = static_cast<int>(sel);
                        UpdateScaleInfo(hDlg, st->scaleIndex);
                    }
                }
                return TRUE;

            case IDC_OPT_DEFAULTS:
                st->working.RestoreDefaults();
                FillList(hDlg, st, 0);
                LoadSlidersFromMap(hDlg, st);
                return TRUE;

            case IDOK:
                StoreSlidersIntoMap(hDlg, st);
                EndDialog(hDlg, IDOK);
                return TRUE;

            case IDCANCEL:
                EndDialog(hDlg, IDCANCEL);
                return TRUE;

            default:
                break;
            }
            break;
        }

        case WM_DESTROY:
        {
            OptionsState* st = StateOf(hDlg);
            if (st && st->oldButtonProc)
            {
                SetWindowLongPtrW(GetDlgItem(hDlg, IDC_OPT_REBIND), GWLP_WNDPROC,
                                  reinterpret_cast<LONG_PTR>(st->oldButtonProc));
                st->oldButtonProc = nullptr;
            }
            break;
        }

        default:
            break;
        }
        return FALSE;
    }
}

bool ShowOptionsDialog(HINSTANCE hInst, HWND parent, InputMap& map, int& scaleIndex)
{
    OptionsState st;
    st.working = map;
    st.scaleIndex = std::clamp(scaleIndex, 0, kScaleCount - 1);

    const INT_PTR result = DialogBoxParamW(hInst, MAKEINTRESOURCEW(IDD_OPTIONS), parent,
                                           OptionsProc, reinterpret_cast<LPARAM>(&st));
    if (result != IDOK)
        return false;

    map = st.working;
    scaleIndex = st.scaleIndex;
    return true;
}
