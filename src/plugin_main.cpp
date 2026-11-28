#include <atomic>
#include <cstring>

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
            if (pDispParams && pDispParams->cArgs >= 1 && pDispParams->rgvarg[0].vt == VT_BSTR &&
                pDispParams->rgvarg[0].bstrVal &&
                wcscmp(pDispParams->rgvarg[0].bstrVal, kPluginCommandId) == 0) {
                ActivateOutlineTool();
            }
            return S_OK;
        }
        case kDispAppOnUpdatePluginCommand: {
            // Args in reverse order: [2]=CommandID (BSTR), [1]=Enabled (VARIANT_BOOL*), [0]=Checked (LONG*)
            if (pDispParams && pDispParams->cArgs >= 3) {
                const VARIANT& v_cmd = pDispParams->rgvarg[2];
                if (v_cmd.vt == VT_BSTR && v_cmd.bstrVal &&
                    wcscmp(v_cmd.bstrVal, kPluginCommandId) == 0) {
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
    void EnsureToolbarButton() {
        ComPtr<IDispatch> bars = GetDispatchProp(app_.Get(), L"CommandBars");
        if (!bars) return;
        Variant bar_v;
        if (FAILED(GetIndexedProp(bars.Get(), L"Item", Variant::FromString(L"Standard"), &bar_v))) {
            return;
        }
        ComPtr<IDispatch> std_bar = bar_v.ToDispatch();
        if (!std_bar) return;
        ComPtr<IDispatch> controls = GetDispatchProp(std_bar.Get(), L"Controls");
        if (!controls) return;

        // Avoid duplicate button across restarts if workspace persisted it
        const int count = GetIntProp(controls.Get(), L"Count", 0);
        for (int i = 1; i <= count; ++i) {
            Variant ctrl_v;
            if (SUCCEEDED(GetIndexedProp(controls.Get(), L"Item", Variant::FromInt(i), &ctrl_v)) &&
                ctrl_v.ToDispatch()) {
                const std::wstring tag = GetStringProp(ctrl_v.ToDispatch().Get(), L"Tag");
                if (tag == kPluginCommandId) {
                    return;
                }
            }
        }

        Variant btn_v;
        if (SUCCEEDED(CallMethod(
                controls.Get(),
                L"AddCustomButton",
                {
                    Variant::FromString(kCmdCategoryPlugins),
                    Variant::FromString(kPluginCommandId),
                    Variant::FromInt(0),
                    Variant::FromBool(true),  // Temporary button so workspace isn't dirtied permanently
                },
                &btn_v)) &&
            btn_v.ToDispatch()) {
            ComPtr<IDispatch> btn = btn_v.ToDispatch();
            PutProp(btn.Get(), L"Tag", Variant::FromString(kPluginCommandId));
            PutProp(btn.Get(), L"Caption", Variant::FromString(kPluginCommandCaption));
            PutProp(btn.Get(), L"ToolTipText", Variant::FromString(kPluginCommandTooltip));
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
