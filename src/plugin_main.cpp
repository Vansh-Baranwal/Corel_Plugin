#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include <objidl.h>
#include <gdiplus.h>

#include "boundary_engine.hpp"
#include "com_utils.hpp"
#include "outline_tool_state.hpp"
#include "vgcore_ids.hpp"

namespace corel_outline {
namespace {

// Raw COM dual interface matching VGCoreAuto.tlb IVGAppPlugin ({B0580005-9AA4-44FD-9547-4F91EB757AC4})
struct __declspec(novtable) IVGAppPluginRaw : public IDispatch {
    virtual HRESULT __stdcall OnLoad(IDispatch* Application) = 0;
    virtual HRESULT __stdcall StartSession() = 0;
    virtual HRESULT __stdcall StopSession() = 0;
    virtual HRESULT __stdcall OnUnload() = 0;
};

class OutlinePlugin final : public IVGAppPluginRaw {
public:
    OutlinePlugin() = default;
    ~OutlinePlugin() = default;

    // IUnknown
    HRESULT __stdcall QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IDispatch) ||
            IsEqualIID(riid, IID_IVGAppPlugin) || IsEqualIID(riid, DIID_DIVGApplicationEvents)) {
            *ppv = static_cast<IVGAppPluginRaw*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG __stdcall AddRef() override {
        return ref_count_.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    ULONG __stdcall Release() override {
        ULONG n = ref_count_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (n == 0) delete this;
        return n;
    }

    // IDispatch (handles DIVGApplicationEvents dispinterface callbacks!)
    HRESULT __stdcall GetTypeInfoCount(UINT* pctinfo) override {
        if (!pctinfo) return E_POINTER;
        *pctinfo = 0;
        return S_OK;
    }

    HRESULT __stdcall GetTypeInfo(UINT, LCID, ITypeInfo**) override {
        return E_NOTIMPL;
    }

    HRESULT __stdcall GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) override {
        return DISP_E_UNKNOWNNAME;
    }

    HRESULT __stdcall Invoke(
        DISPID dispIdMember,
        REFIID,
        LCID,
        WORD,
        DISPPARAMS* pDispParams,
        VARIANT*,
        EXCEPINFO*,
        UINT*) override {
        switch (dispIdMember) {
        case kDispAppOnPluginCommand: {
            if (pDispParams && pDispParams->cArgs >= 1) {
                const std::wstring cmd = VariantToWString(pDispParams->rgvarg[0]);
                if (cmd == kPluginCommandId) {
                    ActivateOutlineTool();
                }
            }
            return S_OK;
        }
        case kDispAppOnUpdatePluginCommand: {
            // Args in reverse order: [2]=CommandID (BSTR), [1]=Enabled (VARIANT_BOOL*), [0]=Checked (LONG*)
            if (pDispParams && pDispParams->cArgs >= 3) {
                const std::wstring cmd = VariantToWString(pDispParams->rgvarg[2]);
                if (cmd == kPluginCommandId) {
                    const bool has_doc = app_ && GetDispatchProp(app_.Get(), L"ActiveDocument");
                    auto set_out_bool = [](const VARIANT& v, bool val) {
                        VARIANT_BOOL vb = val ? VARIANT_TRUE : VARIANT_FALSE;
                        if (v.vt == (VT_BOOL | VT_BYREF) && v.pboolVal) {
                            *v.pboolVal = vb;
                        } else if (v.vt == (VT_VARIANT | VT_BYREF) && v.pvarVal) {
                            VariantClear(v.pvarVal);
                            v.pvarVal->vt = VT_BOOL;
                            v.pvarVal->boolVal = vb;
                        }
                    };
                    auto set_out_int = [](const VARIANT& v, int val) {
                        if (v.vt == (VT_I4 | VT_BYREF) && v.plVal) {
                            *v.plVal = val;
                        } else if (v.vt == (VT_VARIANT | VT_BYREF) && v.pvarVal) {
                            VariantClear(v.pvarVal);
                            v.pvarVal->vt = VT_I4;
                            v.pvarVal->lVal = val;
                        }
                    };
                    set_out_bool(pDispParams->rgvarg[1], has_doc);
                    const std::wstring active_guid =
                        app_ ? GetStringProp(app_.Get(), L"ActiveToolStateGuid") : L"";
                    const int chk = (_wcsicmp(active_guid.c_str(), kToolStateGuid) == 0)
                                        ? cdrCommandChecked
                                        : cdrCommandUnchecked;
                    set_out_int(pDispParams->rgvarg[0], chk);
                }
            }
            return S_OK;
        }
        case kDispAppSelectionChange:
        case kDispAppStart:
        case kDispAppQuit:
            return S_OK;
        default:
            return S_OK;
        }
    }

    // IVGAppPluginRaw
    HRESULT __stdcall OnLoad(IDispatch* Application) override {
        app_.Reset(Application, true);
        if (app_) {
            Variant cookie_v;
            if (SUCCEEDED(CallMethod(
                    app_.Get(),
                    L"AdviseEvents",
                    {Variant::FromDispatch(static_cast<IDispatch*>(this))},
                    &cookie_v))) {
                event_cookie_ = cookie_v.ToInt(0);
            }
        }
        return S_OK;
    }

    HRESULT __stdcall StartSession() override {
        if (!app_) return S_OK;

        CallMethod(
            app_.Get(),
            L"AddPluginCommand",
            {
                Variant::FromString(kPluginCommandId),
                Variant::FromString(kPluginCommandCaption),
                Variant::FromString(kPluginCommandTooltip),
            });

        EnsureToolbarButton();

        // Register interactive tool state (CorelDRAW X7.1+ / v17+ through latest)
        tool_state_.Attach(new OutlineToolState(app_.Get()));
        HRESULT hr = CallMethod(
            app_.Get(),
            L"RegisterToolState",
            {
                Variant::FromString(kToolStateGuid),
                Variant::FromString(kToolStateName),
                Variant::FromDispatch(static_cast<IDispatch*>(tool_state_.Get())),
            });
        tool_state_supported_ = SUCCEEDED(hr);
        return S_OK;
    }

    HRESULT __stdcall StopSession() override {
        if (app_) {
            if (tool_state_supported_) {
                CallMethod(app_.Get(), L"UnregisterToolState", {Variant::FromString(kToolStateGuid)});
            }
            CallMethod(app_.Get(), L"RemovePluginCommand", {Variant::FromString(kPluginCommandId)});
        }
        tool_state_.Reset();
        return S_OK;
    }

    HRESULT __stdcall OnUnload() override {
        if (app_ && event_cookie_ != 0) {
            CallMethod(app_.Get(), L"UnadviseEvents", {Variant::FromInt(event_cookie_)});
            event_cookie_ = 0;
        }
        app_.Reset();
        return S_OK;
    }

private:
    static std::wstring VariantToWString(const VARIANT& v) {
        const VARIANT* src = &v;
        if (v.vt == (VT_VARIANT | VT_BYREF) && v.pvarVal) {
            src = v.pvarVal;
        }
        if (src->vt == VT_BSTR && src->bstrVal) {
            return std::wstring(src->bstrVal, SysStringLen(src->bstrVal));
        }
        if (src->vt == (VT_BSTR | VT_BYREF) && src->pbstrVal && *src->pbstrVal) {
            return std::wstring(*src->pbstrVal, SysStringLen(*src->pbstrVal));
        }
        return {};
    }

    std::wstring EnsureIconFile() {
        std::wstring dir;
        wchar_t local_app[MAX_PATH]{};
        const DWORD env_len = GetEnvironmentVariableW(L"LOCALAPPDATA", local_app, MAX_PATH);
        if (env_len > 0 && env_len < MAX_PATH) {
            dir = std::wstring(local_app) + L"\\CorelOutlinePlugin";
            CreateDirectoryW(dir.c_str(), nullptr);
        } else {
            wchar_t temp_dir[MAX_PATH]{};
            DWORD len = GetTempPathW(MAX_PATH, temp_dir);
            if (len == 0 || len >= MAX_PATH) return {};
            dir = temp_dir;
            if (!dir.empty() && dir.back() == L'\\') dir.pop_back();
        }
        std::wstring path = dir + L"\\ShapeOutlineIcon.png";

        // Build a 32x32 32-bit ARGB icon: dark inner ring + blue outer outline + drag handle
        constexpr int W = 32;
        constexpr int H = 32;
        std::vector<uint32_t> px(W * H, 0x00000000u);
        auto put = [&](int x, int y, uint32_t argb) {
            if (x < 0 || x >= W || y < 0 || y >= H) return;
            px[static_cast<size_t>(y * W + x)] = argb;
        };

        const double cx = 14.5, cy = 15.5;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                const double d = std::hypot(x - cx, y - cy);
                if (d >= 5.0 && d <= 7.6) {
                    put(x, y, 0xFF333333u);  // inner shape
                }
                if (d >= 10.5 && d <= 13.2) {
                    put(x, y, 0xFF0078D7u);  // outer outline
                }
            }
        }
        for (int y = 12; y <= 19; ++y) {
            for (int x = 24; x <= 31; ++x) {
                const bool border = (x == 24 || x == 31 || y == 12 || y == 19);
                put(x, y, border ? 0xFFFFFFFFu : 0xFF0078D7u);  // drag handle dot
            }
        }

        Gdiplus::GdiplusStartupInput gdip_in;
        ULONG_PTR gdip_token = 0;
        if (Gdiplus::GdiplusStartup(&gdip_token, &gdip_in, nullptr) != Gdiplus::Ok) {
            return {};
        }

        {
            Gdiplus::Bitmap bmp(
                W, H, W * 4, PixelFormat32bppARGB, reinterpret_cast<BYTE*>(px.data()));
            // Built-in PNG encoder CLSID: {557CF406-1A04-11D3-9A73-0000F81EF32E}
            static constexpr CLSID kPngClsid = {
                0x557CF406, 0x1A04, 0x11D3, {0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E}};
            bmp.Save(path.c_str(), &kPngClsid, nullptr);
        }

        Gdiplus::GdiplusShutdown(gdip_token);
        return path;
    }

    static void ApplyButtonMetadata(IDispatch* ctrl, const std::wstring& icon_path) {
        if (!ctrl) return;
        PutProp(ctrl, L"Caption", Variant::FromString(kPluginCommandCaption));
        PutProp(ctrl, L"ToolTipText", Variant::FromString(kPluginCommandTooltip));
        PutProp(ctrl, L"DescriptionText", Variant::FromString(kPluginCommandId));
        PutProp(ctrl, L"Visible", Variant::FromBool(true));
        if (!icon_path.empty()) {
            if (FAILED(CallMethod(ctrl, L"SetIcon2", {Variant::FromString(icon_path)}))) {
                CallMethod(ctrl, L"SetCustomIcon", {Variant::FromString(icon_path)});
            }
        }
    }

    static IDispatch* FindPluginControl(IDispatch* controls, ComPtr<IDispatch>* out_holder) {
        if (!controls) return nullptr;
        const int count = GetIntProp(controls, L"Count", 0);
        for (int i = 1; i <= count; ++i) {
            Variant ctrl_v;
            if (SUCCEEDED(GetIndexedProp(controls, L"Item", Variant::FromInt(i), &ctrl_v)) &&
                ctrl_v.ToDispatch()) {
                ComPtr<IDispatch> c = ctrl_v.ToDispatch();
                const std::wstring id = GetStringProp(c.Get(), L"ID");
                const std::wstring cap = GetStringProp(c.Get(), L"Caption");
                const std::wstring desc = GetStringProp(c.Get(), L"DescriptionText");
                if (_wcsicmp(id.c_str(), kUiItemGuid) == 0 ||
                    cap == kPluginCommandCaption ||
                    desc == kPluginCommandId) {
                    if (out_holder) *out_holder = c;
                    return out_holder ? out_holder->Get() : nullptr;
                }
            }
        }
        return nullptr;
    }

    void AddButtonToBar(IDispatch* bar, const std::wstring& icon_path, bool allow_create) {
        if (!bar) return;
        ComPtr<IDispatch> controls = GetDispatchProp(bar, L"Controls");
        if (!controls) return;

        ComPtr<IDispatch> existing;
        if (FindPluginControl(controls.Get(), &existing)) {
            ApplyButtonMetadata(existing.Get(), icon_path);
            return;
        }
        if (!allow_create) return;

        const int count = GetIntProp(controls.Get(), L"Count", 0);
        const int insert_index = (count >= 1) ? 2 : 1;
        Variant btn_v;
        CallMethod(
            controls.Get(),
            L"AddCustomButton",
            {
                Variant::FromString(kCmdCategoryPlugins),
                Variant::FromString(kPluginCommandId),
                Variant::FromInt(insert_index),
                Variant::FromBool(true),
            },
            &btn_v);

        // Rescan Controls rather than trusting AddCustomButton's returned COM object (CorelDRAW
        // returns an adjacent control when Index > 0).
        ComPtr<IDispatch> inserted;
        if (FindPluginControl(controls.Get(), &inserted)) {
            ApplyButtonMetadata(inserted.Get(), icon_path);
        } else if (btn_v.ToDispatch()) {
            ApplyButtonMetadata(btn_v.ToDispatch().Get(), icon_path);
        }
    }

    void EnsureToolbarButton() {
        ComPtr<IDispatch> bars = GetDispatchProp(app_.Get(), L"CommandBars");
        if (!bars) return;
        const std::wstring icon_path = EnsureIconFile();
        const int ver_major = GetIntProp(app_.Get(), L"VersionMajor", 16);
        const bool legacy_com_ui = (ver_major > 0 && ver_major <= 16);

        // 1. Place/refresh button on the docked Standard toolbar
        Variant sbar_v;
        if (SUCCEEDED(GetIndexedProp(bars.Get(), L"Item", Variant::FromString(L"Standard"), &sbar_v)) &&
            sbar_v.ToDispatch()) {
            AddButtonToBar(sbar_v.ToDispatch().Get(), icon_path, legacy_com_ui);
        }

        // 2. Refresh optional "Shape Outline" toolbar if already configured (from installer XML
        // on X7+ or legacy COM on X6); avoid creating an empty floating box on X7+.
        ComPtr<IDispatch> dedicated_bar;
        Variant dbar_v;
        if (SUCCEEDED(GetIndexedProp(
                bars.Get(), L"Item", Variant::FromString(kPluginCommandCaption), &dbar_v))) {
            dedicated_bar = dbar_v.ToDispatch();
        }
        if (!dedicated_bar && legacy_com_ui) {
            Variant added_v;
            if (SUCCEEDED(CallMethod(
                    bars.Get(),
                    L"Add",
                    {
                        Variant::FromString(kPluginCommandCaption),
                        Variant::FromInt(1),  // cuiBarTop
                        Variant::FromBool(true),
                    },
                    &added_v))) {
                dedicated_bar = added_v.ToDispatch();
            }
        }
        if (dedicated_bar) {
            AddButtonToBar(dedicated_bar.Get(), icon_path, legacy_com_ui);
            if (legacy_com_ui) {
                PutProp(dedicated_bar.Get(), L"Visible", Variant::FromBool(false));
            }
        }
    }

    void ActivateOutlineTool() {
        if (!app_) return;
        ComPtr<IDispatch> doc = GetDispatchProp(app_.Get(), L"ActiveDocument");
        if (!doc) return;

        if (tool_state_supported_) {
            // Enter interactive Shape Outline tool state (shows handles & accepts click on source shape)
            HRESULT hr = PutProp(app_.Get(), L"ActiveToolStateGuid", Variant::FromString(kToolStateGuid));
            if (FAILED(hr)) {
                CallMethod(app_.Get(), L"StartTemporaryToolState", {Variant::FromString(kToolStateGuid)});
            }
            return;
        }

        // CorelDRAW v16 (X6) fallback when IVGToolState is unavailable:
        // Use currently selected shape if any, or wait for GetUserClick on the document.
        ComPtr<IDispatch> target_shape = GetDispatchProp(app_.Get(), L"ActiveShape");
        if (!target_shape) {
            double cx = 0.0, cy = 0.0;
            LONG shift = 0;
            Variant res;
            if (SUCCEEDED(CallMethod(
                    doc.Get(),
                    L"GetUserClick",
                    {
                        Variant::ByRefDouble(&cx),
                        Variant::ByRefDouble(&cy),
                        Variant::ByRefInt(&shift),
                        Variant::FromInt(60),
                        Variant::FromBool(true),
                        Variant::FromInt(cdrCursorPickOvertarget),
                    },
                    &res)) &&
                res.ToInt(-1) == 0) {
                ComPtr<IDispatch> page = GetDispatchProp(doc.Get(), L"ActivePage");
                if (page) {
                    Variant hit_v;
                    if (SUCCEEDED(CallMethod(
                            page.Get(),
                            L"FindShapeAtPoint",
                            {Variant::FromDouble(cx), Variant::FromDouble(cy), Variant::FromBool(true)},
                            &hit_v))) {
                        target_shape = hit_v.ToDispatch();
                    }
                }
            }
        }
        if (target_shape && tool_state_) {
            tool_state_->RunOutlineWorkflowForShape(doc.Get(), target_shape.Get());
        }
    }

    std::atomic<ULONG> ref_count_{1};
    ComPtr<IDispatch> app_;
    ComPtr<OutlineToolState> tool_state_;
    int event_cookie_ = 0;
    bool tool_state_supported_ = false;
};

}  // namespace
}  // namespace corel_outline

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

extern "C" DWORD APIENTRY AttachPlugin(void** ppIPlugin) {
    if (!ppIPlugin) return 0;
    *ppIPlugin = new corel_outline::OutlinePlugin();
    return 0x100;
}
