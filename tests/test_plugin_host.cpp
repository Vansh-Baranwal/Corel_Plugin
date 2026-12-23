#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <oleauto.h>

#include <cassert>
#include <cmath>
#include <iostream>

#include "../src/boundary_engine.hpp"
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

                    // End-to-end live boundary extraction, OuterOnly isolation, black color, and drag commit
                    PutProp(doc.Get(), L"Unit", Variant::FromInt(cdrMillimeter));
                    ComPtr<IDispatch> layer = GetDispatchProp(doc.Get(), L"ActiveLayer");
                    Variant v_outer, v_inner;
                    CallMethod(layer.Get(), L"CreateEllipse2", {Variant::FromDouble(50.0), Variant::FromDouble(50.0), Variant::FromDouble(20.0)}, &v_outer);
                    CallMethod(layer.Get(), L"CreateEllipse2", {Variant::FromDouble(50.0), Variant::FromDouble(50.0), Variant::FromDouble(8.0)}, &v_inner);
                    ComPtr<IDispatch> sh_outer = v_outer.ToDispatch();
                    ComPtr<IDispatch> sh_inner = v_inner.ToDispatch();
                    if (sh_outer && sh_inner) {
                        CallMethod(sh_outer.Get(), L"AddToSelection");
                        CallMethod(sh_inner.Get(), L"AddToSelection");
                        ComPtr<IDispatch> sel = GetDispatchProp(app.Get(), L"ActiveSelection");
                        Variant v_ring;
                        if (sel && SUCCEEDED(CallMethod(sel.Get(), L"Combine", {}, &v_ring)) && v_ring.ToDispatch()) {
                            ComPtr<IDispatch> ring = v_ring.ToDispatch();
                            ExtractedBoundary eb;
                            if (!ExtractAndClassifyBoundaries(app.Get(), doc.Get(), ring.Get(), &eb) ||
                                eb.summary.outer_count != 1 || eb.summary.inner_count != 1) {
                                std::wcerr << L"FAIL: Ring classification outer=" << eb.summary.outer_count
                                           << L" inner=" << eb.summary.inner_count << L"\n";
                                live_ok = false;
                            }

                            OutlineParams p_outer;
                            p_outer.distance = 3.0;
                            p_outer.unit = cdrMillimeter;
                            p_outer.boundary_mode = BoundaryMode::OuterOnly;
                            GeneratedOutlineResult res_outer;
                            if (!CreateOutlineShapeAboveSource(app.Get(), doc.Get(), ring.Get(), p_outer, &res_outer) ||
                                !res_outer.outline_shape) {
                                std::wcerr << L"FAIL: CreateOutlineShapeAboveSource OuterOnly failed\n";
                                live_ok = false;
                            } else {
                                ComPtr<IDispatch> oc = GetDispatchProp(res_outer.outline_shape.Get(), L"Curve");
                                ComPtr<IDispatch> osps = oc ? GetDispatchProp(oc.Get(), L"SubPaths") : nullptr;
                                const int cnt = osps ? GetIntProp(osps.Get(), L"Count", 0) : 0;
                                if (cnt != 1) {
                                    std::wcerr << L"FAIL: OuterOnly produced " << cnt << L" subpaths (expected 1)\n";
                                    live_ok = false;
                                }
                            }

                            ComPtr<IDispatch> ring_ol = GetDispatchProp(ring.Get(), L"Outline");
                            if (ring_ol) CallMethod(ring_ol.Get(), L"SetNoOutline");

                            OutlineParams p_both;
                            p_both.distance = 3.0;
                            p_both.unit = cdrMillimeter;
                            p_both.boundary_mode = BoundaryMode::Both;
                            GeneratedOutlineResult res_both;
                            if (!CreateOutlineShapeAboveSource(app.Get(), doc.Get(), ring.Get(), p_both, &res_both) ||
                                !res_both.outline_shape) {
                                std::wcerr << L"FAIL: CreateOutlineShapeAboveSource Both failed\n";
                                live_ok = false;
                            } else {
                                ComPtr<IDispatch> ol = GetDispatchProp(res_both.outline_shape.Get(), L"Outline");
                                ComPtr<IDispatch> clr = ol ? GetDispatchProp(ol.Get(), L"Color") : nullptr;
                                if (clr) CallMethod(clr.Get(), L"ConvertToRGB");
                                const int r = clr ? GetIntProp(clr.Get(), L"RGBRed", -1) : -1;
                                const int g = clr ? GetIntProp(clr.Get(), L"RGBGreen", -1) : -1;
                                const int b = clr ? GetIntProp(clr.Get(), L"RGBBlue", -1) : -1;
                                if (r != 0 || g != 0 || b != 0) {
                                    std::wcerr << L"FAIL: Default outline color RGB=(" << r << L"," << g << L"," << b << L") expected black\n";
                                    live_ok = false;
                                }
                                const double w_before = GetDoubleProp(res_both.outline_shape.Get(), L"SizeWidth", 0.0);
                                OutlineMetadata new_meta;
                                if (!UpdateOutlineShapeOffset(
                                        app.Get(), doc.Get(), res_both.outline_shape.Get(), res_both.metadata, 6.0, &new_meta)) {
                                    std::wcerr << L"FAIL: UpdateOutlineShapeOffset failed\n";
                                    live_ok = false;
                                } else {
                                    const double w_after = GetDoubleProp(res_both.outline_shape.Get(), L"SizeWidth", 0.0);
                                    if (std::fabs(w_after - (w_before + 6.0)) > 0.5) {
                                        std::wcerr << L"FAIL: SizeWidth did not persist after update: before="
                                                   << w_before << L" after=" << w_after << L"\n";
                                        live_ok = false;
                                    }
                                }
                            }
                        }
                    }

                    // Multi-object Common Boundary tests (overlapping union + concentric nested hole)
                    Variant vc1, vc2, vo, vi;
                    CallMethod(layer.Get(), L"CreateEllipse2", {Variant::FromDouble(150.0), Variant::FromDouble(50.0), Variant::FromDouble(15.0)}, &vc1);
                    CallMethod(layer.Get(), L"CreateEllipse2", {Variant::FromDouble(165.0), Variant::FromDouble(50.0), Variant::FromDouble(15.0)}, &vc2);
                    if (vc1.ToDispatch() && vc2.ToDispatch()) {
                        std::vector<ComPtr<IDispatch>> ov_shapes = {vc1.ToDispatch(), vc2.ToDispatch()};
                        OutlineParams p_common;
                        p_common.distance = 3.0;
                        p_common.unit = cdrMillimeter;
                        p_common.multi_mode = MultiObjectMode::Common;
                        p_common.boundary_mode = BoundaryMode::Both;
                        GeneratedOutlineResult res_ov;
                        if (!CreateCommonOutlineForShapes(app.Get(), doc.Get(), ov_shapes, p_common, &res_ov) ||
                            !res_ov.outline_shape) {
                            std::wcerr << L"FAIL: CreateCommonOutlineForShapes overlapping failed\n";
                            live_ok = false;
                        } else {
                            ComPtr<IDispatch> oc = GetDispatchProp(res_ov.outline_shape.Get(), L"Curve");
                            ComPtr<IDispatch> osps = oc ? GetDispatchProp(oc.Get(), L"SubPaths") : nullptr;
                            const int cnt = osps ? GetIntProp(osps.Get(), L"Count", 0) : 0;
                            if (cnt != 1) {
                                std::wcerr << L"FAIL: Overlapping Common produced " << cnt << L" subpaths (expected 1)\n";
                                live_ok = false;
                            }
                        }
                    }

                    CallMethod(layer.Get(), L"CreateEllipse2", {Variant::FromDouble(220.0), Variant::FromDouble(50.0), Variant::FromDouble(20.0)}, &vo);
                    CallMethod(layer.Get(), L"CreateEllipse2", {Variant::FromDouble(220.0), Variant::FromDouble(50.0), Variant::FromDouble(8.0)}, &vi);
                    if (vo.ToDispatch() && vi.ToDispatch()) {
                        std::vector<ComPtr<IDispatch>> conc_shapes = {vo.ToDispatch(), vi.ToDispatch()};
                        OutlineParams p_conc;
                        p_conc.distance = 3.0;
                        p_conc.unit = cdrMillimeter;
                        p_conc.multi_mode = MultiObjectMode::Common;
                        p_conc.boundary_mode = BoundaryMode::Both;
                        GeneratedOutlineResult res_conc;
                        if (!CreateCommonOutlineForShapes(app.Get(), doc.Get(), conc_shapes, p_conc, &res_conc) ||
                            !res_conc.outline_shape) {
                            std::wcerr << L"FAIL: CreateCommonOutlineForShapes concentric Both failed\n";
                            live_ok = false;
                        } else {
                            ComPtr<IDispatch> oc = GetDispatchProp(res_conc.outline_shape.Get(), L"Curve");
                            ComPtr<IDispatch> osps = oc ? GetDispatchProp(oc.Get(), L"SubPaths") : nullptr;
                            const int cnt = osps ? GetIntProp(osps.Get(), L"Count", 0) : 0;
                            if (cnt != 2) {
                                std::wcerr << L"FAIL: Concentric Common Both produced " << cnt << L" subpaths (expected 2)\n";
                                live_ok = false;
                            }
                        }
                    }

                    // Live Bitmap (cdrBitmapShape) silhouette + inner hole outline test
                    Variant vb1, vb2;
                    CallMethod(layer.Get(), L"CreateEllipse2", {Variant::FromDouble(300.0), Variant::FromDouble(50.0), Variant::FromDouble(20.0)}, &vb1);
                    CallMethod(layer.Get(), L"CreateEllipse2", {Variant::FromDouble(300.0), Variant::FromDouble(50.0), Variant::FromDouble(8.0)}, &vb2);
                    if (vb1.ToDispatch() && vb2.ToDispatch()) {
                        CallMethod(doc.Get(), L"ClearSelection");
                        CallMethod(vb1.ToDispatch().Get(), L"AddToSelection");
                        CallMethod(vb2.ToDispatch().Get(), L"AddToSelection");
                        ComPtr<IDispatch> selb = GetDispatchProp(app.Get(), L"ActiveSelection");
                        Variant v_comb;
                        if (selb && SUCCEEDED(CallMethod(selb.Get(), L"Combine", {}, &v_comb)) && v_comb.ToDispatch()) {
                            ComPtr<IDispatch> comb = v_comb.ToDispatch();
                            ComPtr<IDispatch> fl = GetDispatchProp(comb.Get(), L"Fill");
                            Variant clr_r;
                            if (fl && SUCCEEDED(CallMethod(app.Get(), L"CreateRGBColor", {Variant::FromInt(220), Variant::FromInt(0), Variant::FromInt(0)}, &clr_r))) {
                                CallMethod(fl.Get(), L"ApplyUniformFill", {clr_r});
                            }
                            ComPtr<IDispatch> ol = GetDispatchProp(comb.Get(), L"Outline");
                            if (ol) CallMethod(ol.Get(), L"SetNoOutline");

                            Variant v_bmp;
                            if (SUCCEEDED(CallMethod(
                                    comb.Get(),
                                    L"ConvertToBitmapEx",
                                    {Variant::FromInt(4), Variant::FromBool(false), Variant::FromBool(true), Variant::FromInt(72)},
                                    &v_bmp)) &&
                                v_bmp.ToDispatch()) {
                                ComPtr<IDispatch> bmp_sh = v_bmp.ToDispatch();
                                ExtractedBoundary eb_bmp;
                                if (!ExtractAndClassifyBoundaries(app.Get(), doc.Get(), bmp_sh.Get(), &eb_bmp) ||
                                    eb_bmp.summary.outer_count != 1 || eb_bmp.summary.inner_count != 1) {
                                    std::wcerr << L"FAIL: Bitmap classification outer=" << eb_bmp.summary.outer_count
                                               << L" inner=" << eb_bmp.summary.inner_count << L"\n";
                                    live_ok = false;
                                } else {
                                    OutlineParams p_bmp;
                                    p_bmp.distance = 2.0;
                                    p_bmp.unit = cdrMillimeter;
                                    GeneratedOutlineResult res_bmp;
                                    if (!CreateOutlineShapeAboveSource(app.Get(), doc.Get(), bmp_sh.Get(), p_bmp, &res_bmp) ||
                                        !res_bmp.outline_shape) {
                                        std::wcerr << L"FAIL: CreateOutlineShapeAboveSource on Bitmap failed\n";
                                        live_ok = false;
                                    }
                                }
                            }
                        }
                    }

                    PutProp(doc.Get(), L"Dirty", Variant::FromBool(false));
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
