#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <oleauto.h>

#include <cassert>
#include <iostream>

#include "../src/com_utils.hpp"
#include "../src/vgcore_ids.hpp"

using namespace corel_outline;

struct __declspec(novtable) IVGAppPluginRaw : public IDispatch {
    virtual HRESULT __stdcall OnLoad(IDispatch* Application) = 0;
    virtual HRESULT __stdcall StartSession() = 0;
    virtual HRESULT __stdcall StopSession() = 0;
    virtual HRESULT __stdcall OnUnload() = 0;
};

using AttachPluginFn = DWORD(APIENTRY*)(void** ppIPlugin);

int main() {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    assert(SUCCEEDED(hr));

    HMODULE mod = LoadLibraryW(L"dist\\x64\\ShapeOutlinePlugin.cpg");
    if (!mod) {
        std::cerr << "Failed to load dist\\x64\\ShapeOutlinePlugin.cpg, err=" << GetLastError() << "\n";
        CoUninitialize();
        return 1;
    }

    auto attach = reinterpret_cast<AttachPluginFn>(GetProcAddress(mod, "AttachPlugin"));
    assert(attach != nullptr);

    void* raw_plugin = nullptr;
    const DWORD ver = attach(&raw_plugin);
    assert(ver == 0x100);
    assert(raw_plugin != nullptr);

    IVGAppPluginRaw* plugin = nullptr;
    hr = reinterpret_cast<IUnknown*>(raw_plugin)->QueryInterface(
        IID_IVGAppPlugin, reinterpret_cast<void**>(&plugin));
    assert(SUCCEEDED(hr) && plugin != nullptr);
    reinterpret_cast<IUnknown*>(raw_plugin)->Release();

    // Verify DIVGApplicationEvents QI succeeds too
    IDispatch* sink = nullptr;
    hr = plugin->QueryInterface(DIID_DIVGApplicationEvents, reinterpret_cast<void**>(&sink));
    assert(SUCCEEDED(hr) && sink != nullptr);
    sink->Release();

    std::cout << "[PASS] AttachPlugin + IVGAppPlugin QI + DIVGApplicationEvents QI\n";

    // Connect to live CorelDRAW COM and run OnLoad -> StartSession -> StopSession -> OnUnload
    CLSID clsid{};
    if (SUCCEEDED(CLSIDFromProgID(L"CorelDRAW.Application", &clsid))) {
        ComPtr<IDispatch> app;
        hr = CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, IID_IDispatch, reinterpret_cast<void**>(app.Put()));
        if (SUCCEEDED(hr) && app) {
            hr = plugin->OnLoad(app.Get());
            assert(SUCCEEDED(hr));
            hr = plugin->StartSession();
            assert(SUCCEEDED(hr));

            // Verify plugin can inspect CommandBars and roundtrip ToolState (with an open doc).
            bool live_ok = true;
            ComPtr<IDispatch> bars = GetDispatchProp(app.Get(), L"CommandBars");
            if (!bars) live_ok = false;
            if (live_ok) {
                Variant sbar_v;
                HRESULT sbar_hr = GetIndexedProp(bars.Get(), L"Item", Variant::FromString(L"Standard"), &sbar_v);
                if (FAILED(sbar_hr) || !sbar_v.ToDispatch()) {
                    live_ok = false;
                } else {
                    ComPtr<IDispatch> ctrls = GetDispatchProp(sbar_v.ToDispatch().Get(), L"Controls");
                    if (!ctrls || GetIntProp(ctrls.Get(), L"Count", 0) < 1) live_ok = false;
                }
            }

            const int ver_major = GetIntProp(app.Get(), L"VersionMajor", 16);
            if (live_ok && ver_major >= 17) {
                Variant doc_v;
                HRESULT doc_hr = CallMethod(app.Get(), L"CreateDocument", {}, &doc_v);
                ComPtr<IDispatch> doc = doc_v.ToDispatch();
                if (SUCCEEDED(doc_hr) && doc) {
                    HRESULT ts_hr = PutProp(app.Get(), L"ActiveToolStateGuid", Variant::FromString(kToolStateGuid));
                    const std::wstring active = GetStringProp(app.Get(), L"ActiveToolStateGuid");
                    if (FAILED(ts_hr) || _wcsicmp(active.c_str(), kToolStateGuid) != 0) {
                        std::wcerr << L"FAIL: ActiveToolStateGuid mismatch: got '" << active << L"'\n";
                        live_ok = false;
                    }
                    PutProp(app.Get(), L"ActiveTool", Variant::FromInt(0));
                    CallMethod(doc.Get(), L"Close");
                } else {
                    std::cout << "[WARN] CreateDocument unavailable; skipping ToolState roundtrip\n";
                }
            }

            hr = plugin->StopSession();
            assert(SUCCEEDED(hr));
            hr = plugin->OnUnload();
            assert(SUCCEEDED(hr));
            CallMethod(app.Get(), L"Quit");
            assert(live_ok);
            std::cout << "[PASS] Live CorelDRAW OnLoad + StartSession + ToolState + StopSession + OnUnload verified\n";
        } else {
            std::cout << "[SKIP] CorelDRAW local COM server could not be started (hr=0x"
                      << std::hex << hr << std::dec << ")\n";
        }
    }

    plugin->Release();
    FreeLibrary(mod);
    CoUninitialize();
    std::cout << "Plugin host integration test passed.\n";
    return 0;
}
