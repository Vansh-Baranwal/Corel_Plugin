#include "outline_dialog.hpp"

#include <commctrl.h>
#include <cstdlib>
#include <string>
#include <vector>

namespace corel_outline {
namespace {

enum ControlId : int {
    kCtrlSummaryLabel = 1001,
    kCtrlDistanceEdit = 1002,
    kCtrlUnitCombo = 1003,
    kCtrlBoundaryCombo = 1004,
    kCtrlInnerDirCombo = 1005,
    kCtrlCornerCombo = 1006,
    kCtrlStrokeWidthEdit = 1007,
    kCtrlMultiModeCombo = 1008,
    kCtrlOkBtn = IDOK,
    kCtrlCancelBtn = IDCANCEL,
};

struct DialogState {
    const BoundarySummary* summary = nullptr;
    OutlineParams* params = nullptr;
    HFONT ui_font = nullptr;
    bool done = false;
    bool accepted = false;
    HWND hwnd_dist = nullptr;
    HWND hwnd_unit = nullptr;
    HWND hwnd_multi = nullptr;
    HWND hwnd_boundary = nullptr;
    HWND hwnd_inner_dir = nullptr;
    HWND hwnd_corner = nullptr;
    HWND hwnd_width = nullptr;
};

int ScaleDpi(HWND hwnd, int px) {
    HDC hdc = GetDC(hwnd);
    int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return MulDiv(px, dpi, 96);
}

HFONT CreateUiFont(HWND hwnd) {
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        return CreateFontIndirectW(&ncm.lfMessageFont);
    }
    return CreateFontW(
        -ScaleDpi(hwnd, 13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        L"Segoe UI");
}

void AddLabel(HWND parent, HFONT font, int x, int y, int w, int h, const wchar_t* text, int id = -1) {
    HWND ctrl = CreateWindowExW(
        0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT,
        ScaleDpi(parent, x), ScaleDpi(parent, y), ScaleDpi(parent, w), ScaleDpi(parent, h),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
    SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

HWND AddEdit(HWND parent, HFONT font, int x, int y, int w, int h, int id, const wchar_t* initial) {
    HWND ctrl = CreateWindowExW(
        WS_EX_CLIENTEDGE, L"EDIT", initial,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        ScaleDpi(parent, x), ScaleDpi(parent, y), ScaleDpi(parent, w), ScaleDpi(parent, h),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
    SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return ctrl;
}

HWND AddCombo(HWND parent, HFONT font, int x, int y, int w, int drop_h, int id) {
    HWND ctrl = CreateWindowExW(
        0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        ScaleDpi(parent, x), ScaleDpi(parent, y), ScaleDpi(parent, w), ScaleDpi(parent, drop_h),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
    SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return ctrl;
}

std::wstring GetWindowTextStr(HWND hwnd) {
    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return {};
    std::wstring s(static_cast<size_t>(len) + 1, L'\0');
    GetWindowTextW(hwnd, s.data(), len + 1);
    s.resize(static_cast<size_t>(len));
    return s;
}

bool TryParseDouble(const std::wstring& s, double* out) {
    if (s.empty() || !out) return false;
    wchar_t* end = nullptr;
    double v = std::wcstod(s.c_str(), &end);
    if (end == s.c_str()) return false;
    while (*end == L' ' || *end == L'\t') ++end;
    if (*end != L'\0') return false;
    *out = v;
    return true;
}

void UpdateInnerDirectionEnable(DialogState* state) {
    if (!state || !state->hwnd_boundary || !state->hwnd_inner_dir) return;
    int sel = static_cast<int>(SendMessageW(state->hwnd_boundary, CB_GETCURSEL, 0, 0));
    bool enable_inner = (sel != static_cast<int>(BoundaryMode::OuterOnly));
    EnableWindow(state->hwnd_inner_dir, enable_inner ? TRUE : FALSE);
}

LRESULT CALLBACK OutlineDialogWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        state = reinterpret_cast<DialogState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));

        state->ui_font = CreateUiFont(hwnd);
        HFONT f = state->ui_font;

        const bool is_multi = (state->summary && state->summary->selected_shape_count > 1);
        wchar_t summary_buf[192]{};
        if (state->summary && is_multi) {
            swprintf_s(
                summary_buf,
                L"Selected %d objects (%d outer, %d inner boundaries)",
                state->summary->selected_shape_count,
                state->summary->outer_count,
                state->summary->inner_count);
        } else if (state->summary) {
            swprintf_s(
                summary_buf,
                L"Detected boundaries: %d outer, %d inner (hole)%s",
                state->summary->outer_count,
                state->summary->inner_count,
                state->summary->open_count > 0 ? L" (+open paths)" : L"");
        } else {
            wcscpy_s(summary_buf, L"Detected boundaries: ready");
        }
        AddLabel(hwnd, f, 16, 14, 340, 20, summary_buf, kCtrlSummaryLabel);

        AddLabel(hwnd, f, 16, 44, 130, 20, L"Outline Distance:", -1);
        wchar_t dist_buf[64]{};
        swprintf_s(dist_buf, L"%.4g", state->params->distance);
        state->hwnd_dist = AddEdit(hwnd, f, 152, 41, 100, 24, kCtrlDistanceEdit, dist_buf);

        state->hwnd_unit = AddCombo(hwnd, f, 260, 41, 100, 180, kCtrlUnitCombo);
        int unit_sel = 0;
        const auto& units = SupportedUnits();
        for (size_t i = 0; i < units.size(); ++i) {
            SendMessageW(state->hwnd_unit, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(units[i].short_name));
            if (units[i].cdr_unit == state->params->unit) {
                unit_sel = static_cast<int>(i);
            }
        }
        SendMessageW(state->hwnd_unit, CB_SETCURSEL, unit_sel, 0);

        int y_off = 0;
        if (is_multi) {
            AddLabel(hwnd, f, 16, 78, 130, 20, L"Multi-Object Mode:", -1);
            state->hwnd_multi = AddCombo(hwnd, f, 152, 75, 208, 100, kCtrlMultiModeCombo);
            SendMessageW(
                state->hwnd_multi, CB_ADDSTRING, 0,
                reinterpret_cast<LPARAM>(L"Separate (Each Object)"));
            SendMessageW(
                state->hwnd_multi, CB_ADDSTRING, 0,
                reinterpret_cast<LPARAM>(L"Common Boundary (Merged)"));
            SendMessageW(
                state->hwnd_multi, CB_SETCURSEL, static_cast<int>(state->params->multi_mode), 0);
            y_off = 34;
        }

        AddLabel(hwnd, f, 16, 78 + y_off, 130, 20, L"Boundaries:", -1);
        state->hwnd_boundary = AddCombo(hwnd, f, 152, 75 + y_off, 208, 120, kCtrlBoundaryCombo);
        SendMessageW(state->hwnd_boundary, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Both (Outer + Inner)"));
        SendMessageW(state->hwnd_boundary, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Outer Boundary Only"));
        SendMessageW(state->hwnd_boundary, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Inner Boundary Only (Holes)"));
        SendMessageW(state->hwnd_boundary, CB_SETCURSEL, static_cast<int>(state->params->boundary_mode), 0);

        AddLabel(hwnd, f, 16, 112 + y_off, 130, 20, L"Inner Hole Offset:", -1);
        state->hwnd_inner_dir = AddCombo(hwnd, f, 152, 109 + y_off, 208, 100, kCtrlInnerDirCombo);
        SendMessageW(
            state->hwnd_inner_dir, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(L"Standard Solid (Outer +, Hole -)"));
        SendMessageW(
            state->hwnd_inner_dir, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(L"Expand Both Outward (+)"));
        SendMessageW(state->hwnd_inner_dir, CB_SETCURSEL, static_cast<int>(state->params->inner_direction), 0);

        AddLabel(hwnd, f, 16, 146 + y_off, 130, 20, L"Corner Style:", -1);
        state->hwnd_corner = AddCombo(hwnd, f, 152, 143 + y_off, 208, 120, kCtrlCornerCombo);
        SendMessageW(state->hwnd_corner, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Round"));
        SendMessageW(state->hwnd_corner, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Miter"));
        SendMessageW(state->hwnd_corner, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Bevel"));
        SendMessageW(state->hwnd_corner, CB_SETCURSEL, static_cast<int>(state->params->corner_choice), 0);

        AddLabel(hwnd, f, 16, 180 + y_off, 130, 20, L"Outline Width (pt):", -1);
        wchar_t width_buf[64]{};
        swprintf_s(width_buf, L"%.3g", state->params->outline_width_pt);
        state->hwnd_width = AddEdit(hwnd, f, 152, 177 + y_off, 100, 24, kCtrlStrokeWidthEdit, width_buf);

        HWND btn_ok = CreateWindowExW(
            0, L"BUTTON", L"Create Outline",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
            ScaleDpi(hwnd, 152), ScaleDpi(hwnd, 218 + y_off), ScaleDpi(hwnd, 112), ScaleDpi(hwnd, 28),
            hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlOkBtn)), nullptr, nullptr);
        SendMessageW(btn_ok, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);

        HWND btn_cancel = CreateWindowExW(
            0, L"BUTTON", L"Cancel",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            ScaleDpi(hwnd, 272), ScaleDpi(hwnd, 218 + y_off), ScaleDpi(hwnd, 88), ScaleDpi(hwnd, 28),
            hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlCancelBtn)), nullptr, nullptr);
        SendMessageW(btn_cancel, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);

        UpdateInnerDirectionEnable(state);
        SetFocus(state->hwnd_dist);
        SendMessageW(state->hwnd_dist, EM_SETSEL, 0, -1);
        return 0;
    }

    case WM_COMMAND: {
        const int id = LOWORD(wparam);
        const int code = HIWORD(wparam);
        if (id == kCtrlBoundaryCombo && code == CBN_SELCHANGE) {
            UpdateInnerDirectionEnable(state);
            return 0;
        }
        if (id == kCtrlOkBtn && state) {
            double dist = 0.0;
            if (!TryParseDouble(GetWindowTextStr(state->hwnd_dist), &dist)) {
                MessageBoxW(hwnd, L"Please enter a valid numeric outline distance.", L"Shape Outline", MB_ICONWARNING);
                SetFocus(state->hwnd_dist);
                return 0;
            }
            double width_pt = 0.5;
            if (!TryParseDouble(GetWindowTextStr(state->hwnd_width), &width_pt) || width_pt < 0.0) {
                MessageBoxW(hwnd, L"Please enter a non-negative outline stroke width (in pt).", L"Shape Outline", MB_ICONWARNING);
                SetFocus(state->hwnd_width);
                return 0;
            }

            int unit_idx = static_cast<int>(SendMessageW(state->hwnd_unit, CB_GETCURSEL, 0, 0));
            const auto& units = SupportedUnits();
            if (unit_idx >= 0 && unit_idx < static_cast<int>(units.size())) {
                state->params->unit = units[static_cast<size_t>(unit_idx)].cdr_unit;
            }
            state->params->distance = dist;
            if (state->hwnd_multi) {
                state->params->multi_mode =
                    static_cast<MultiObjectMode>(SendMessageW(state->hwnd_multi, CB_GETCURSEL, 0, 0));
            }
            state->params->boundary_mode =
                static_cast<BoundaryMode>(SendMessageW(state->hwnd_boundary, CB_GETCURSEL, 0, 0));
            state->params->inner_direction =
                static_cast<InnerDirection>(SendMessageW(state->hwnd_inner_dir, CB_GETCURSEL, 0, 0));
            state->params->corner_choice =
                static_cast<CornerChoice>(SendMessageW(state->hwnd_corner, CB_GETCURSEL, 0, 0));
            state->params->outline_width_pt = width_pt;

            state->accepted = true;
            state->done = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (id == kCtrlCancelBtn && state) {
            state->accepted = false;
            state->done = true;
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }

    case WM_CLOSE:
        if (state) {
            state->accepted = false;
            state->done = true;
        }
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        if (state && state->ui_font) {
            DeleteObject(state->ui_font);
            state->ui_font = nullptr;
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

}  // namespace

bool ShowOutlineInputDialog(
    HWND parent_hwnd,
    const BoundarySummary& summary,
    OutlineParams* params) {
    if (!params) return false;

    static const wchar_t* kClassName = L"CorelOutlinePluginDialogClass";
    static bool registered = false;
    HMODULE hinst = nullptr;
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&OutlineDialogWndProc),
        &hinst);
    if (!hinst) hinst = GetModuleHandleW(nullptr);
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = OutlineDialogWndProc;
        wc.hInstance = hinst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kClassName;
        RegisterClassExW(&wc);
        registered = true;
    }

    DialogState state;
    state.summary = &summary;
    state.params = params;

    RECT parent_rect{};
    if (parent_hwnd && GetWindowRect(parent_hwnd, &parent_rect)) {
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &parent_rect, 0);
    }

    int w = ScaleDpi(parent_hwnd, 384);
    int h = ScaleDpi(parent_hwnd, (summary.selected_shape_count > 1) ? 330 : 296);
    int x = parent_rect.left + ((parent_rect.right - parent_rect.left) - w) / 2;
    int y = parent_rect.top + ((parent_rect.bottom - parent_rect.top) - h) / 2;

    if (parent_hwnd) EnableWindow(parent_hwnd, FALSE);

    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE,
        kClassName,
        L"Shape Outline Generator",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, w, h,
        parent_hwnd, nullptr, hinst, &state);

    if (!dlg) {
        if (parent_hwnd) EnableWindow(parent_hwnd, TRUE);
        return false;
    }

    MSG msg;
    while (!state.done && IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(dlg, WM_CLOSE, 0, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(kCtrlOkBtn, BN_CLICKED), 0);
            continue;
        }
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (parent_hwnd) {
        EnableWindow(parent_hwnd, TRUE);
        SetForegroundWindow(parent_hwnd);
    }
    return state.accepted;
}

}  // namespace corel_outline
