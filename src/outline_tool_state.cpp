#include "outline_tool_state.hpp"

#include <cmath>

#include "outline_dialog.hpp"

namespace corel_outline {
namespace {

void CollectHandlesFromShapes(
    IDispatch* app,
    IDispatch* shapes,
    std::vector<ActiveHandleEntry>* out_handles) {
    if (!app || !shapes || !out_handles) return;
    const int count = GetIntProp(shapes, L"Count", 0);
    for (int i = 1; i <= count; ++i) {
        Variant item_v;
        if (FAILED(GetIndexedProp(shapes, L"Item", Variant::FromInt(i), &item_v))) continue;
        ComPtr<IDispatch> shape = item_v.ToDispatch();
        if (!shape) continue;

        OutlineMetadata meta;
        if (TryReadOutlineMetadata(shape.Get(), &meta)) {
            // Re-sync anchor position if the shape was moved in the document
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
            if (SUCCEEDED(CallMethod(
                    shape.Get(),
                    L"GetBoundingBox",
                    {
                        Variant::ByRefDouble(&x1),
                        Variant::ByRefDouble(&y1),
                        Variant::ByRefDouble(&x2),
                        Variant::ByRefDouble(&y2),
                        Variant::FromBool(false),
                    }))) {
                const double cx = 0.5 * (x1 + x2);
                const double cy = 0.5 * (y1 + y2);
                const double dx = cx - meta.current_center_x;
                const double dy = cy - meta.current_center_y;
                if (std::fabs(dx) > 1e-6 || std::fabs(dy) > 1e-6) {
                    meta.anchor_x += dx;
                    meta.anchor_y += dy;
                    meta.current_center_x = cx;
                    meta.current_center_y = cy;
                }
            }

            Variant h_v;
            if (SUCCEEDED(CallMethod(app, L"CreateOnScreenHandle", {}, &h_v)) && h_v.ToDispatch()) {
                ComPtr<IDispatch> handle = h_v.ToDispatch();
                CallMethod(handle.Get(), L"SetHandleColor", {Variant::FromInt(RGB(0, 120, 215))});
                CallMethod(
                    handle.Get(),
                    L"SetPosition",
                    {Variant::FromDouble(meta.anchor_x), Variant::FromDouble(meta.anchor_y)});
                CallMethod(handle.Get(), L"Show");

                ActiveHandleEntry entry;
                entry.shape = shape;
                entry.on_screen_handle = handle;
                entry.meta = meta;
                out_handles->push_back(std::move(entry));
            }
        }
    }
}

ComPtr<IDispatch> PickShapeAtPoint(IDispatch* doc, IDispatch* page, double x, double y) {
    if (!page) return nullptr;

    double hot_area = 0.05;
    if (doc) {
        ComPtr<IDispatch> app = GetDispatchProp(doc, L"Application");
        ComPtr<IDispatch> win = app ? GetDispatchProp(app.Get(), L"ActiveWindow") : nullptr;
        if (win) {
            Variant dist_v;
            if (SUCCEEDED(CallMethod(
                    win.Get(), L"ScreenDistanceToDocumentDistance", {Variant::FromDouble(6.0)}, &dist_v))) {
                hot_area = std::max(1e-5, dist_v.ToDouble(0.05));
            }
        }
    }

    Variant hit_v;
    if (SUCCEEDED(CallMethod(
            page,
            L"SelectShapesAtPoint",
            {
                Variant::FromDouble(x),
                Variant::FromDouble(y),
                Variant::FromBool(true),
                Variant::FromDouble(hot_area),
            },
            &hit_v))) {
        ComPtr<IDispatch> hit = hit_v.ToDispatch();
        if (hit) {
            // SelectShapesAtPoint returns a Selection Shape (or ShapeRange-like container);
            // inspect its child Shapes if Type == cdrSelectionShape (8).
            const int t = GetIntProp(hit.Get(), L"Type", cdrNoShape);
            if (t == cdrSelectionShape) {
                ComPtr<IDispatch> children = GetDispatchProp(hit.Get(), L"Shapes");
                const int cnt = children ? GetIntProp(children.Get(), L"Count", 0) : 0;
                if (cnt > 0) {
                    Variant first_v;
                    if (SUCCEEDED(GetIndexedProp(children.Get(), L"Item", Variant::FromInt(1), &first_v))) {
                        return first_v.ToDispatch();
                    }
                }
            } else if (t != cdrNoShape) {
                return hit;
            }
        }
    }

    Variant find_v;
    if (SUCCEEDED(CallMethod(
            page,
            L"FindShapeAtPoint",
            {Variant::FromDouble(x), Variant::FromDouble(y), Variant::FromBool(true)},
            &find_v))) {
        return find_v.ToDispatch();
    }
    return nullptr;
}

}  // namespace

OutlineToolState::OutlineToolState(IDispatch* app) : app_(app, true) {}

OutlineToolState::~OutlineToolState() {
    ClearHandles();
}

HRESULT __stdcall OutlineToolState::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IDispatch) ||
        IsEqualIID(riid, IID_IVGToolState)) {
        *ppv = static_cast<IVGToolStateRaw*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

ULONG __stdcall OutlineToolState::AddRef() {
    return ref_count_.fetch_add(1, std::memory_order_relaxed) + 1;
}

ULONG __stdcall OutlineToolState::Release() {
    ULONG n = ref_count_.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (n == 0) delete this;
    return n;
}

HRESULT __stdcall OutlineToolState::GetTypeInfoCount(UINT* pctinfo) {
    if (!pctinfo) return E_POINTER;
    *pctinfo = 0;
    return S_OK;
}

HRESULT __stdcall OutlineToolState::GetTypeInfo(UINT, LCID, ITypeInfo**) {
    return E_NOTIMPL;
}

HRESULT __stdcall OutlineToolState::GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) {
    return DISP_E_UNKNOWNNAME;
}

HRESULT __stdcall OutlineToolState::Invoke(
    DISPID, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*, UINT*) {
    return DISP_E_MEMBERNOTFOUND;
}

HWND OutlineToolState::GetMainWindowHandle() const {
    if (!app_) return nullptr;
    ComPtr<IDispatch> win = GetDispatchProp(app_.Get(), L"ActiveWindow");
    if (win) {
        int h = GetIntProp(win.Get(), L"Handle", 0);
        if (h != 0) return reinterpret_cast<HWND>(static_cast<INT_PTR>(h));
    }
    ComPtr<IDispatch> app_win = GetDispatchProp(app_.Get(), L"AppWindow");
    if (app_win) {
        int h = GetIntProp(app_win.Get(), L"Handle", 0);
        if (h != 0) return reinterpret_cast<HWND>(static_cast<INT_PTR>(h));
    }
    return GetActiveWindow();
}

void OutlineToolState::ClearHandles() {
    for (auto& h : handles_) {
        if (h.on_screen_handle) {
            CallMethod(h.on_screen_handle.Get(), L"Hide");
        }
    }
    handles_.clear();
}

void OutlineToolState::HideDragOverlays() {
    if (preview_curve_) CallMethod(preview_curve_.Get(), L"Hide");
    if (preview_text_) CallMethod(preview_text_.Get(), L"Hide");
}

void OutlineToolState::RefreshPageHandles() {
    ClearHandles();
    if (!app_) return;
    ComPtr<IDispatch> doc = GetDispatchProp(app_.Get(), L"ActiveDocument");
    if (!doc) return;
    doc_ = doc;

    ComPtr<IDispatch> page = GetDispatchProp(doc.Get(), L"ActivePage");
    if (!page) return;
    ComPtr<IDispatch> shapes = GetDispatchProp(page.Get(), L"Shapes");
    if (!shapes) return;

    CollectHandlesFromShapes(app_.Get(), shapes.Get(), &handles_);
}

int OutlineToolState::HitTestHandle(double x, double y) {
    for (int i = static_cast<int>(handles_.size()) - 1; i >= 0; --i) {
        IDispatch* h = handles_[static_cast<size_t>(i)].on_screen_handle.Get();
        if (!h) continue;
        Variant on_v;
        if (SUCCEEDED(CallMethod(
                h, L"get_IsOnHandle", {Variant::FromDouble(x), Variant::FromDouble(y)}, &on_v)) &&
            on_v.ToBool(false)) {
            return i;
        }
        // Also try property-get spelling IsOnHandle
        if (SUCCEEDED(DispatchInvoke(
                h, DISPATCH_PROPERTYGET | DISPATCH_METHOD, L"IsOnHandle",
                {Variant::FromDouble(x), Variant::FromDouble(y)}, &on_v)) &&
            on_v.ToBool(false)) {
            return i;
        }
    }
    return -1;
}

bool OutlineToolState::RunOutlineWorkflowForShape(IDispatch* doc, IDispatch* source_shape) {
    if (!app_ || !doc || !source_shape) return false;

    ExtractedBoundary extracted;
    if (!ExtractAndClassifyBoundaries(app_.Get(), doc, source_shape, &extracted)) {
        MessageBoxW(
            GetMainWindowHandle(),
            L"The clicked object has no convertible vector outline.",
            L"Shape Outline",
            MB_ICONINFORMATION);
        return false;
    }

    OutlineParams params = last_params_;
    // Default dialog unit to the active document unit on first invocation
    if (params.distance == 3.0) {
        const int doc_unit = GetIntProp(doc, L"Unit", cdrMillimeter);
        if (FindUnitByCdrId(doc_unit)->cdr_unit == doc_unit) {
            params.unit = doc_unit;
        }
    }

    if (!ShowOutlineInputDialog(GetMainWindowHandle(), extracted.summary, &params)) {
        return false;
    }
    last_params_ = params;

    GeneratedOutlineResult gen;
    if (!CreateOutlineShapeAboveSource(app_.Get(), doc, source_shape, params, &gen)) {
        MessageBoxW(
            GetMainWindowHandle(),
            gen.error_message.empty() ? L"Failed to create shape outline." : gen.error_message.c_str(),
            L"Shape Outline",
            MB_ICONWARNING);
        return false;
    }

    RefreshPageHandles();
    CallMethod(app_.Get(), L"Refresh");
    return true;
}

HRESULT __stdcall OutlineToolState::OnStartState(IDispatch* StateAttributes) {
    attrs_.Reset(StateAttributes, true);
    is_dragging_ = false;
    drag_index_ = -1;
    drag_has_cached_extracted_ = false;

    if (attrs_) {
        PutProp(attrs_.Get(), L"AllowTempPickState", Variant::FromBool(true));
        PutProp(attrs_.Get(), L"AllowAutopan", Variant::FromBool(true));
        PutProp(attrs_.Get(), L"CanUpdateSelectionOnMouseClick", Variant::FromBool(false));
        PutProp(attrs_.Get(), L"DeselectOnLButtonDown", Variant::FromBool(false));
        CallMethod(attrs_.Get(), L"SetCursor", {Variant::FromInt(cdrCursorPickOvertarget)});
        PutProp(
            attrs_.Get(),
            L"StatusInfo",
            Variant::FromString(
                L"Shape Outline: Click a source object to create an outline, or drag an outline handle to resize."));
    }

    if (app_) {
        if (!preview_curve_) {
            Variant c_v;
            if (SUCCEEDED(CallMethod(app_.Get(), L"CreateOnScreenCurve", {}, &c_v))) {
                preview_curve_ = c_v.ToDispatch();
            }
        }
        if (preview_curve_) {
            CallMethod(
                preview_curve_.Get(),
                L"SetPen",
                {Variant::FromInt(RGB(0, 120, 215)), Variant::FromInt(2), Variant::FromInt(cdrOnScreenCurvePenDash)});
            CallMethod(preview_curve_.Get(), L"SetNoBrush");
            CallMethod(preview_curve_.Get(), L"Hide");
        }

        if (!preview_text_) {
            Variant t_v;
            if (SUCCEEDED(CallMethod(app_.Get(), L"CreateOnScreenText", {}, &t_v))) {
                preview_text_ = t_v.ToDispatch();
            }
        }
        if (preview_text_) {
            CallMethod(preview_text_.Get(), L"SetTextColor", {Variant::FromInt(RGB(0, 90, 175))});
            CallMethod(preview_text_.Get(), L"SetPixelOffset", {Variant::FromInt(14), Variant::FromInt(-18)});
            CallMethod(preview_text_.Get(), L"Hide");
        }
    }

    RefreshPageHandles();
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnExitState() {
    EndDrag(false);
    HideDragOverlays();
    ClearHandles();
    preview_curve_.Reset();
    preview_text_.Reset();
    attrs_.Reset();
    doc_.Reset();
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnMouseMove(IDispatch* pt) {
    if (!pt || !app_) return S_OK;
    const double x = GetDoubleProp(pt, L"x", 0.0);
    const double y = GetDoubleProp(pt, L"y", 0.0);

    if (!is_dragging_) {
        bool any_hot = false;
        for (size_t i = 0; i < handles_.size(); ++i) {
            IDispatch* h = handles_[i].on_screen_handle.Get();
            if (!h) continue;
            CallMethod(h, L"UpdateHotTracking", {Variant::FromDouble(x), Variant::FromDouble(y)});
            if (!any_hot && GetBoolProp(h, L"IsHotTracked", false)) {
                any_hot = true;
                if (preview_text_) {
                    const auto* u = FindUnitByCdrId(handles_[i].meta.unit);
                    wchar_t tip[128]{};
                    swprintf_s(tip, L"Drag to resize (%.2f %s)", handles_[i].meta.distance, u->short_name);
                    CallMethod(
                        preview_text_.Get(),
                        L"SetTextAndPosition",
                        {
                            Variant::FromString(tip),
                            Variant::FromDouble(x),
                            Variant::FromDouble(y),
                            Variant::FromInt(cdrLeftOnScreenText),
                            Variant::FromDouble(0.0),
                            Variant::FromDouble(0.0),
                        });
                    CallMethod(preview_text_.Get(), L"Show");
                }
            }
        }
        if (!any_hot && preview_text_) {
            CallMethod(preview_text_.Get(), L"Hide");
        }
        if (attrs_) {
            CallMethod(
                attrs_.Get(),
                L"SetCursor",
                {Variant::FromInt(any_hot ? cdrCursorWinSizeAll : cdrCursorPickOvertarget)});
        }
        return S_OK;
    }

    if (drag_index_ < 0 || drag_index_ >= static_cast<int>(handles_.size())) return S_OK;
    auto& entry = handles_[static_cast<size_t>(drag_index_)];
    IDispatch* doc = doc_.Get();
    if (!doc) return S_OK;

    const int doc_unit = GetIntProp(doc, L"Unit", cdrInch);
    const double delta_doc = ComputeSignedNormalProjection(
        drag_start_x_, drag_start_y_, x, y, entry.meta.normal_x, entry.meta.normal_y);
    const double delta_user = AppConvertUnits(app_.Get(), delta_doc, doc_unit, entry.meta.unit);
    drag_current_offset_user_ = entry.meta.distance + delta_user;

    const auto* unit_info = FindUnitByCdrId(entry.meta.unit);
    const std::wstring label =
        FormatDragDistanceText(delta_user, drag_current_offset_user_, unit_info->short_name);

    if (attrs_) {
        PutProp(attrs_.Get(), L"StatusInfo", Variant::FromString(label));
    }

    if (preview_text_) {
        CallMethod(
            preview_text_.Get(),
            L"SetTextAndPosition",
            {
                Variant::FromString(label),
                Variant::FromDouble(x),
                Variant::FromDouble(y),
                Variant::FromInt(cdrLeftOnScreenText),
                Variant::FromDouble(0.0),
                Variant::FromDouble(0.0),
            });
        CallMethod(preview_text_.Get(), L"Show");
    }

    if (entry.on_screen_handle) {
        const double hx = entry.meta.anchor_x + entry.meta.normal_x * delta_doc;
        const double hy = entry.meta.anchor_y + entry.meta.normal_y * delta_doc;
        CallMethod(entry.on_screen_handle.Get(), L"SetPosition", {Variant::FromDouble(hx), Variant::FromDouble(hy)});
    }

    // Throttle live contour preview to <= 60 Hz for high responsiveness on complex irregular shapes
    const ULONGLONG now = GetTickCount64();
    if (now - last_preview_tick_ >= 16) {
        last_preview_tick_ = now;
        ComPtr<IDispatch> crv;
        if (drag_has_cached_extracted_) {
            OutlineParams p;
            p.distance = drag_current_offset_user_;
            p.unit = entry.meta.unit;
            p.boundary_mode = entry.meta.boundary_mode;
            p.inner_direction = entry.meta.inner_direction;
            p.corner_choice = entry.meta.corner_choice;
            p.outline_width_pt = entry.meta.outline_width_pt;
            crv = BuildOffsetCurve(app_.Get(), doc, drag_cached_extracted_, p, nullptr);
        } else {
            crv = ComputePreviewCurveFromMetadata(
                app_.Get(), doc, entry.shape.Get(), entry.meta, drag_current_offset_user_);
        }
        if (crv && preview_curve_) {
            CallMethod(preview_curve_.Get(), L"SetCurve", {Variant::FromDispatch(crv.Get())});
            CallMethod(preview_curve_.Get(), L"Show");
        }
    }

    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnLButtonDown(IDispatch* pt) {
    if (!pt || !app_) return S_OK;
    const double x = GetDoubleProp(pt, L"x", 0.0);
    const double y = GetDoubleProp(pt, L"y", 0.0);

    const int hit = HitTestHandle(x, y);
    if (hit >= 0) {
        is_dragging_ = true;
        drag_index_ = hit;
        drag_start_x_ = x;
        drag_start_y_ = y;
        drag_current_offset_user_ = handles_[static_cast<size_t>(hit)].meta.distance;
        last_preview_tick_ = 0;

        // Cache classified base curves once on drag start so OnMouseMove is O(1) contour
        drag_has_cached_extracted_ = false;
        if (doc_ && handles_[static_cast<size_t>(hit)].shape) {
            ComPtr<IDispatch> props = GetDispatchProp(handles_[static_cast<size_t>(hit)].shape.Get(), L"Properties");
            Variant crv_v;
            if (props && SUCCEEDED(CallMethod(props.Get(), L"GetCurve", {Variant::FromString(kPropBaseCurveKey)}, &crv_v)) &&
                crv_v.ToDispatch()) {
                // Use ComputePreviewCurveFromMetadata on first drag frame if moved; cache extracted for static case
                ComPtr<IDispatch> base = crv_v.ToDispatch();
                ComPtr<IDispatch> doc = doc_;
                double cx = 0, cy = 0;
                const auto& m = handles_[static_cast<size_t>(hit)].meta;
                double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
                if (SUCCEEDED(CallMethod(
                        handles_[static_cast<size_t>(hit)].shape.Get(),
                        L"GetBoundingBox",
                        {Variant::ByRefDouble(&x1), Variant::ByRefDouble(&y1), Variant::ByRefDouble(&x2), Variant::ByRefDouble(&y2), Variant::FromBool(false)}))) {
                    cx = 0.5 * (x1 + x2);
                    cy = 0.5 * (y1 + y2);
                    if (std::fabs(cx - m.current_center_x) <= 1e-6 && std::fabs(cy - m.current_center_y) <= 1e-6) {
                        // Fast path: shape has not moved; classify once right here
                        ExtractedBoundary ex;
                        Variant outer_v, inner_v;
                        if (SUCCEEDED(CallMethod(doc.Get(), L"CreateCurve", {}, &outer_v)) &&
                            SUCCEEDED(CallMethod(doc.Get(), L"CreateCurve", {}, &inner_v))) {
                            ex.full_curve = base;
                            ex.outer_curve = outer_v.ToDispatch();
                            ex.inner_curve = inner_v.ToDispatch();
                            ComPtr<IDispatch> sps = GetDispatchProp(base.Get(), L"SubPaths");
                            const int spc = sps ? GetIntProp(sps.Get(), L"Count", 0) : 0;
                            if (spc > 0) {
                                std::vector<ComPtr<IDispatch>> sp_objs;
                                std::vector<SubpathBounds> bnds;
                                for (int i = 1; i <= spc; ++i) {
                                    Variant sp_v;
                                    if (SUCCEEDED(GetIndexedProp(sps.Get(), L"Item", Variant::FromInt(i), &sp_v)) && sp_v.ToDispatch()) {
                                        ComPtr<IDispatch> sp = sp_v.ToDispatch();
                                        SubpathBounds sb;
                                        double bx1 = 0, by1 = 0, bx2 = 0, by2 = 0;
                                        if (SUCCEEDED(CallMethod(sp.Get(), L"GetBoundingBox", {Variant::ByRefDouble(&bx1), Variant::ByRefDouble(&by1), Variant::ByRefDouble(&bx2), Variant::ByRefDouble(&by2)}))) {
                                            sb.left = std::min(bx1, bx2);
                                            sb.right = std::max(bx1, bx2);
                                            sb.bottom = std::min(by1, by2);
                                            sb.top = std::max(by1, by2);
                                            sb.closed = GetBoolProp(sp.Get(), L"Closed", true);
                                            sb.abs_area = std::fabs(GetDoubleProp(sp.Get(), L"Area", 0.0));
                                            sp_objs.push_back(sp);
                                            bnds.push_back(sb);
                                        }
                                    }
                                }
                                auto roles = ClassifySubpathNesting(bnds, [&](size_t oi, size_t ii) -> bool {
                                    for (double t : {0.5, 0.15, 0.85}) {
                                        double px = 0, py = 0;
                                        if (SUCCEEDED(CallMethod(sp_objs[ii].Get(), L"GetPointPositionAt", {Variant::ByRefDouble(&px), Variant::ByRefDouble(&py), Variant::FromDouble(t), Variant::FromInt(cdrRelativeSegmentOffset)}))) {
                                            Variant iv;
                                            if (SUCCEEDED(CallMethod(sp_objs[oi].Get(), L"IsPointInside", {Variant::FromDouble(px), Variant::FromDouble(py)}, &iv)) && iv.ToBool(false)) {
                                                return true;
                                            }
                                        }
                                    }
                                    return false;
                                });
                                for (size_t i = 0; i < sp_objs.size(); ++i) {
                                    Variant copy_v;
                                    if (FAILED(CallMethod(sp_objs[i].Get(), L"GetCopy", {}, &copy_v)) || !copy_v.ToDispatch()) continue;
                                    if (!bnds[i].closed) {
                                        ++ex.summary.open_count;
                                        CallMethod(ex.outer_curve.Get(), L"AppendCurve", {Variant::FromDispatch(copy_v.ToDispatch().Get())});
                                    } else if (roles[i] == BoundaryRole::Outer) {
                                        ++ex.summary.outer_count;
                                        CallMethod(ex.outer_curve.Get(), L"AppendCurve", {Variant::FromDispatch(copy_v.ToDispatch().Get())});
                                    } else {
                                        ++ex.summary.inner_count;
                                        CallMethod(ex.inner_curve.Get(), L"AppendCurve", {Variant::FromDispatch(copy_v.ToDispatch().Get())});
                                    }
                                }
                                drag_cached_extracted_ = std::move(ex);
                                drag_has_cached_extracted_ = true;
                            }
                        }
                    }
                }
            }
        }

        if (attrs_) CallMethod(attrs_.Get(), L"CaptureMouse");
    }
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnLButtonDownLeaveGrace(IDispatch*) {
    return S_OK;
}

void OutlineToolState::EndDrag(bool commit) {
    if (!is_dragging_) return;
    is_dragging_ = false;
    drag_has_cached_extracted_ = false;
    if (attrs_) CallMethod(attrs_.Get(), L"ReleaseMouse");
    HideDragOverlays();

    if (commit && drag_index_ >= 0 && drag_index_ < static_cast<int>(handles_.size()) && doc_) {
        auto& entry = handles_[static_cast<size_t>(drag_index_)];
        OutlineMetadata new_meta;
        if (UpdateOutlineShapeOffset(
                app_.Get(), doc_.Get(), entry.shape.Get(), entry.meta, drag_current_offset_user_, &new_meta)) {
            entry.meta = new_meta;
        }
        if (entry.on_screen_handle) {
            CallMethod(
                entry.on_screen_handle.Get(),
                L"SetPosition",
                {Variant::FromDouble(entry.meta.anchor_x), Variant::FromDouble(entry.meta.anchor_y)});
        }
        if (app_) CallMethod(app_.Get(), L"Refresh");
    } else if (drag_index_ >= 0 && drag_index_ < static_cast<int>(handles_.size())) {
        auto& entry = handles_[static_cast<size_t>(drag_index_)];
        if (entry.on_screen_handle) {
            CallMethod(
                entry.on_screen_handle.Get(),
                L"SetPosition",
                {Variant::FromDouble(entry.meta.anchor_x), Variant::FromDouble(entry.meta.anchor_y)});
        }
    }
    drag_index_ = -1;
}

HRESULT __stdcall OutlineToolState::OnLButtonUp(IDispatch*) {
    if (is_dragging_) {
        EndDrag(true);
    }
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnLButtonDblClick(IDispatch*) {
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnClick(IDispatch* pt, VARIANT_BOOL* Handled) {
    if (Handled) *Handled = VARIANT_FALSE;
    if (!pt || !app_) return S_OK;
    if (is_dragging_) {
        EndDrag(true);
        if (Handled) *Handled = VARIANT_TRUE;
        return S_OK;
    }

    const double x = GetDoubleProp(pt, L"x", 0.0);
    const double y = GetDoubleProp(pt, L"y", 0.0);
    if (HitTestHandle(x, y) >= 0) {
        if (Handled) *Handled = VARIANT_TRUE;
        return S_OK;
    }

    ComPtr<IDispatch> doc = GetDispatchProp(app_.Get(), L"ActiveDocument");
    if (!doc) return S_OK;
    ComPtr<IDispatch> page = GetDispatchProp(doc.Get(), L"ActivePage");
    if (!page) return S_OK;

    ComPtr<IDispatch> clicked = PickShapeAtPoint(doc.Get(), page.Get(), x, y);
    if (!clicked) return S_OK;

    // If user clicked an outline-tagged shape directly, open dialog preloaded with its offset to edit
    OutlineMetadata existing_meta;
    if (TryReadOutlineMetadata(clicked.Get(), &existing_meta)) {
        OutlineParams p;
        p.distance = existing_meta.distance;
        p.unit = existing_meta.unit;
        p.boundary_mode = existing_meta.boundary_mode;
        p.inner_direction = existing_meta.inner_direction;
        p.corner_choice = existing_meta.corner_choice;
        p.outline_width_pt = existing_meta.outline_width_pt;
        BoundarySummary sum;
        ComPtr<IDispatch> crv = GetDispatchProp(clicked.Get(), L"Curve");
        if (crv) {
            ComPtr<IDispatch> sps = GetDispatchProp(crv.Get(), L"SubPaths");
            sum.outer_count = sps ? GetIntProp(sps.Get(), L"Count", 1) : 1;
        }
        if (ShowOutlineInputDialog(GetMainWindowHandle(), sum, &p)) {
            existing_meta.unit = p.unit;
            existing_meta.boundary_mode = p.boundary_mode;
            existing_meta.inner_direction = p.inner_direction;
            existing_meta.corner_choice = p.corner_choice;
            existing_meta.outline_width_pt = p.outline_width_pt;
            UpdateOutlineShapeOffset(app_.Get(), doc.Get(), clicked.Get(), existing_meta, p.distance, nullptr);
            RefreshPageHandles();
            CallMethod(app_.Get(), L"Refresh");
        }
        if (Handled) *Handled = VARIANT_TRUE;
        return S_OK;
    }

    RunOutlineWorkflowForShape(doc.Get(), clicked.Get());
    if (Handled) *Handled = VARIANT_TRUE;
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnRButtonDown(IDispatch*, VARIANT_BOOL* Handled) {
    if (Handled) *Handled = VARIANT_FALSE;
    if (is_dragging_) {
        EndDrag(false);
        if (Handled) *Handled = VARIANT_TRUE;
    }
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnRButtonUp(IDispatch*, VARIANT_BOOL* Handled) {
    if (Handled) *Handled = VARIANT_FALSE;
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnKeyDown(LONG KeyCode, VARIANT_BOOL* Handled) {
    if (Handled) *Handled = VARIANT_FALSE;
    if (KeyCode == VK_ESCAPE) {
        if (is_dragging_) {
            EndDrag(false);
            if (Handled) *Handled = VARIANT_TRUE;
        } else if (attrs_) {
            CallMethod(attrs_.Get(), L"ExitTemporaryToolState");
            if (Handled) *Handled = VARIANT_TRUE;
        }
    }
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnKeyUp(LONG, VARIANT_BOOL* Handled) {
    if (Handled) *Handled = VARIANT_FALSE;
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnDelete(VARIANT_BOOL* Handled) {
    if (Handled) *Handled = VARIANT_FALSE;
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnAbort() {
    EndDrag(false);
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnCommit(IDispatch*) {
    EndDrag(true);
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnSnapMouse(IDispatch*, VARIANT_BOOL* Handled) {
    if (Handled) *Handled = VARIANT_FALSE;
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnTimer(LONG, LONG) {
    return S_OK;
}

HRESULT __stdcall OutlineToolState::get_IsDrawing(VARIANT_BOOL* pVal) {
    if (!pVal) return E_POINTER;
    *pVal = is_dragging_ ? VARIANT_TRUE : VARIANT_FALSE;
    return S_OK;
}

}  // namespace corel_outline
