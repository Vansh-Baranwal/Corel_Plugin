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

            // Verify plugin registered its command, dedicated toolbar, and tool state
            ComPtr<IDispatch> bars = GetDispatchProp(app.Get(), L"CommandBars");
            assert(bars);
            Variant bar_v;
            HRESULT bar_hr = GetIndexedProp(bars.Get(), L"Item", Variant::FromString(kPluginCommandCaption), &bar_v);
            assert(SUCCEEDED(bar_hr) && bar_v.ToDispatch());
            ComPtr<IDispatch> ctrls = GetDispatchProp(bar_v.ToDispatch().Get(), L"Controls");
            assert(ctrls && GetIntProp(ctrls.Get(), L"Count", 0) >= 1);
            std::cout << "[PASS] Live CorelDRAW OnLoad + StartSession + Shape Outline toolbar verified\n";

            hr = plugin->StopSession();
            assert(SUCCEEDED(hr));
            hr = plugin->OnUnload();
            assert(SUCCEEDED(hr));
            CallMethod(app.Get(), L"Quit");
            std::cout << "[PASS] Live CorelDRAW StopSession + OnUnload succeeded\n";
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
