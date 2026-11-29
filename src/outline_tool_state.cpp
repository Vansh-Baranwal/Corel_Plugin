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
            double x = 0, y = 0, w = 0, h = 0;
            if (SUCCEEDED(CallMethod(
                    shape.Get(),
                    L"GetBoundingBox",
                    {
                        Variant::ByRefDouble(&x),
                        Variant::ByRefDouble(&y),
                        Variant::ByRefDouble(&w),
                        Variant::ByRefDouble(&h),
                        Variant::FromBool(false),
                    }))) {
                const double cx = x + 0.5 * w;
                const double cy = y + 0.5 * h;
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
                    win.Get(), L"ScreenDistanceToDocumentDistance", {Variant::FromDouble(12.0)}, &dist_v))) {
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
            &find_v)) &&
        find_v.ToDispatch()) {
        return find_v.ToDispatch();
    }

    // Fallback: scan page shapes from top z-order for IsOnShape or bounding-box hit
    ComPtr<IDispatch> shapes = GetDispatchProp(page, L"Shapes");
    if (!shapes) return nullptr;
    const int count = GetIntProp(shapes.Get(), L"Count", 0);
    ComPtr<IDispatch> bbox_match;
    double best_area = 1e30;
    for (int i = 1; i <= count; ++i) {
        Variant sv;
        if (FAILED(GetIndexedProp(shapes.Get(), L"Item", Variant::FromInt(i), &sv)) || !sv.ToDispatch()) {
            continue;
        }
        ComPtr<IDispatch> sh = sv.ToDispatch();
        Variant on_v;
        if (SUCCEEDED(CallMethod(
                sh.Get(),
                L"IsOnShape",
                {Variant::FromDouble(x), Variant::FromDouble(y), Variant::FromDouble(hot_area)},
                &on_v)) &&
            on_v.ToInt(0) != 0) {
            return sh;
        }
        double bx = 0, by = 0, bw = 0, bh = 0;
        if (SUCCEEDED(CallMethod(
                sh.Get(),
                L"GetBoundingBox",
                {
                    Variant::ByRefDouble(&bx),
                    Variant::ByRefDouble(&by),
                    Variant::ByRefDouble(&bw),
                    Variant::ByRefDouble(&bh),
                    Variant::FromBool(false),
                }))) {
            const double left = bx - hot_area;
            const double right = bx + bw + hot_area;
            const double bottom = by - hot_area;
            const double top = by + bh + hot_area;
            if (x >= left && x <= right && y >= bottom && y <= top) {
                const double area = (right - left) * (top - bottom);
                if (area < best_area) {
                    best_area = area;
                    bbox_match = sh;
                }
            }
        }
    }
    return bbox_match;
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
    if (!app_) return GetActiveWindow();
    ComPtr<IDispatch> app_win = GetDispatchProp(app_.Get(), L"AppWindow");
    if (app_win) {
        int h = GetIntProp(app_win.Get(), L"Handle", 0);
        if (h != 0) return reinterpret_cast<HWND>(static_cast<INT_PTR>(h));
    }
    ComPtr<IDispatch> win = GetDispatchProp(app_.Get(), L"ActiveWindow");
    if (win) {
        int h = GetIntProp(win.Get(), L"Handle", 0);
        if (h != 0) {
            HWND hwnd = reinterpret_cast<HWND>(static_cast<INT_PTR>(h));
            HWND root = GetAncestor(hwnd, GA_ROOT);
            return root ? root : hwnd;
        }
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
    std::vector<ComPtr<IDispatch>> shapes;
    shapes.emplace_back(source_shape, true);
    return RunOutlineWorkflowForShapes(doc, shapes);
}

bool OutlineToolState::RunOutlineWorkflowForShapes(
    IDispatch* doc,
    const std::vector<ComPtr<IDispatch>>& shapes) {
    if (!app_ || !doc || shapes.empty()) return false;

    if (shapes.size() == 1) {
        ExtractedBoundary extracted;
        if (!ExtractAndClassifyBoundaries(app_.Get(), doc, shapes[0].Get(), &extracted)) {
            MessageBoxW(
                GetMainWindowHandle(),
                L"The clicked object has no convertible vector outline.",
                L"Shape Outline",
                MB_ICONINFORMATION);
            return false;
        }
        extracted.summary.selected_shape_count = 1;

        OutlineParams params = last_params_;
        if (params.distance == 0.5) {
            const int doc_unit = GetIntProp(doc, L"Unit", cdrMillimeter);
            if (FindUnitByCdrId(doc_unit)->cdr_unit == doc_unit) {
                params.unit = doc_unit;
            }
        }

        if (!ShowOutlineInputDialog(GetMainWindowHandle(), extracted.summary, &params)) {
            if (attrs_) CallMethod(attrs_.Get(), L"SetFocus");
            return false;
        }
        if (attrs_) CallMethod(attrs_.Get(), L"SetFocus");
        last_params_ = params;

        GeneratedOutlineResult gen;
        if (!CreateOutlineShapeAboveSource(app_.Get(), doc, shapes[0].Get(), params, &gen)) {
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

    // Multiple objects selected: summarize boundaries in memory without mutating document/Undo stack
    BoundarySummary multi_summary;
    multi_summary.selected_shape_count = static_cast<int>(shapes.size());
    for (const auto& sh : shapes) {
        ExtractedBoundary each_eb;
        if (ExtractAndClassifyBoundaries(app_.Get(), doc, sh.Get(), &each_eb)) {
            multi_summary.outer_count += each_eb.summary.outer_count;
            multi_summary.inner_count += each_eb.summary.inner_count;
            multi_summary.open_count += each_eb.summary.open_count;
        }
    }
    if (multi_summary.outer_count + multi_summary.inner_count + multi_summary.open_count == 0) {
        MessageBoxW(
            GetMainWindowHandle(),
            L"None of the selected objects contain convertible vector outlines.",
            L"Shape Outline",
            MB_ICONINFORMATION);
        return false;
    }

    OutlineParams params = last_params_;
    if (params.distance == 0.5) {
        const int doc_unit = GetIntProp(doc, L"Unit", cdrMillimeter);
        if (FindUnitByCdrId(doc_unit)->cdr_unit == doc_unit) {
            params.unit = doc_unit;
        }
    }

    if (!ShowOutlineInputDialog(GetMainWindowHandle(), multi_summary, &params)) {
        if (attrs_) CallMethod(attrs_.Get(), L"SetFocus");
        return false;
    }
    if (attrs_) CallMethod(attrs_.Get(), L"SetFocus");
    last_params_ = params;

    if (params.multi_mode == MultiObjectMode::Common) {
        GeneratedOutlineResult gen;
        if (!CreateCommonOutlineForShapes(app_.Get(), doc, shapes, params, &gen)) {
            MessageBoxW(
                GetMainWindowHandle(),
                gen.error_message.empty() ? L"Failed to create common shape outline." : gen.error_message.c_str(),
                L"Shape Outline",
                MB_ICONWARNING);
            return false;
        }
    } else {
        CallMethod(doc, L"BeginCommandGroup", {Variant::FromString(L"Generate Shape Outlines")});
        std::vector<ComPtr<IDispatch>> created;
        std::wstring last_err;
        for (const auto& sh : shapes) {
            GeneratedOutlineResult gen;
            if (CreateOutlineShapeAboveSource(app_.Get(), doc, sh.Get(), params, &gen) && gen.outline_shape) {
                created.push_back(gen.outline_shape);
            } else if (!gen.error_message.empty()) {
                last_err = gen.error_message;
            }
        }
        CallMethod(doc, L"EndCommandGroup");
        if (created.empty()) {
            MessageBoxW(
                GetMainWindowHandle(),
                last_err.empty() ? L"Failed to create shape outlines." : last_err.c_str(),
                L"Shape Outline",
                MB_ICONWARNING);
            return false;
        }
        CallMethod(doc, L"ClearSelection");
        for (const auto& cr : created) {
            CallMethod(cr.Get(), L"AddToSelection");
        }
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
    is_marquee_ = false;
    marquee_pending_ = false;
    marquee_moved_ = false;
    suppress_next_click_ = false;

    if (attrs_) {
        PutProp(attrs_.Get(), L"AllowTempPickState", Variant::FromBool(true));
        PutProp(attrs_.Get(), L"AllowAutopan", Variant::FromBool(true));
        PutProp(attrs_.Get(), L"AllowContextMenu", Variant::FromBool(true));
        PutProp(attrs_.Get(), L"CanUpdateSelectionOnMouseClick", Variant::FromBool(true));
        PutProp(attrs_.Get(), L"DeselectOnLButtonDown", Variant::FromBool(true));
        PutProp(attrs_.Get(), L"EnterGraceStateOnLButtonDown", Variant::FromBool(true));
        CallMethod(attrs_.Get(), L"SetCursor", {Variant::FromInt(cdrCursorPickOvertarget)});
        PutProp(
            attrs_.Get(),
            L"StatusInfo",
            Variant::FromString(
                L"Shape Outline: Click a shape, drag a box to select multiple objects, or drag a handle to resize."));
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

        if (!marquee_curve_) {
            Variant mc_v;
            if (SUCCEEDED(CallMethod(app_.Get(), L"CreateOnScreenCurve", {}, &mc_v))) {
                marquee_curve_ = mc_v.ToDispatch();
            }
        }
        if (marquee_curve_) {
            CallMethod(
                marquee_curve_.Get(),
                L"SetPen",
                {Variant::FromInt(RGB(0, 120, 215)), Variant::FromInt(1), Variant::FromInt(cdrOnScreenCurvePenDash)});
            CallMethod(marquee_curve_.Get(), L"SetNoBrush");
            CallMethod(marquee_curve_.Get(), L"Hide");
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
    ComPtr<OutlineToolState> self_guard(this, true);
    EndDrag(false);
    if (is_marquee_) {
        is_marquee_ = false;
        marquee_moved_ = false;
        if (attrs_) CallMethod(attrs_.Get(), L"ReleaseMouse");
    }
    if (marquee_curve_) CallMethod(marquee_curve_.Get(), L"Hide");
    HideDragOverlays();
    ClearHandles();
    preview_curve_.Reset();
    marquee_curve_.Reset();
    preview_text_.Reset();
    attrs_.Reset();
    doc_.Reset();
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnMouseMove(IDispatch* pt) {
    ComPtr<OutlineToolState> self_guard(this, true);
    if (!pt || !app_) return S_OK;
    const double x = GetDoubleProp(pt, L"x", 0.0);
    const double y = GetDoubleProp(pt, L"y", 0.0);

    if (is_marquee_) {
        marquee_curr_x_ = x;
        marquee_curr_y_ = y;
        double drag_thresh = 0.04;
        ComPtr<IDispatch> win = GetDispatchProp(app_.Get(), L"ActiveWindow");
        if (win) {
            Variant dv;
            if (SUCCEEDED(CallMethod(win.Get(), L"ScreenDistanceToDocumentDistance", {Variant::FromDouble(5.0)}, &dv))) {
                drag_thresh = std::max(1e-5, dv.ToDouble(0.04));
            }
        }
        if (std::hypot(x - marquee_start_x_, y - marquee_start_y_) > drag_thresh) {
            marquee_moved_ = true;
        }
        ComPtr<IDispatch> active_doc = GetDispatchProp(app_.Get(), L"ActiveDocument");
        if (marquee_moved_ && active_doc && marquee_curve_) {
            const double x1 = std::min(marquee_start_x_, marquee_curr_x_);
            const double x2 = std::max(marquee_start_x_, marquee_curr_x_);
            const double y1 = std::min(marquee_start_y_, marquee_curr_y_);
            const double y2 = std::max(marquee_start_y_, marquee_curr_y_);
            Variant crv_v;
            if (SUCCEEDED(CallMethod(active_doc.Get(), L"CreateCurve", {}, &crv_v)) && crv_v.ToDispatch()) {
                ComPtr<IDispatch> mcrv = crv_v.ToDispatch();
                Variant sp_v;
                if (SUCCEEDED(CallMethod(mcrv.Get(), L"CreateSubPath", {Variant::FromDouble(x1), Variant::FromDouble(y1)}, &sp_v)) &&
                    sp_v.ToDispatch()) {
                    ComPtr<IDispatch> sp = sp_v.ToDispatch();
                    CallMethod(sp.Get(), L"AppendLineSegment", {Variant::FromDouble(x2), Variant::FromDouble(y1), Variant::FromBool(false)});
                    CallMethod(sp.Get(), L"AppendLineSegment", {Variant::FromDouble(x2), Variant::FromDouble(y2), Variant::FromBool(false)});
                    CallMethod(sp.Get(), L"AppendLineSegment", {Variant::FromDouble(x1), Variant::FromDouble(y2), Variant::FromBool(false)});
                    PutProp(sp.Get(), L"Closed", Variant::FromBool(true));
                    CallMethod(marquee_curve_.Get(), L"SetCurve", {Variant::FromDispatch(mcrv.Get())});
                    CallMethod(marquee_curve_.Get(), L"Show");
                }
            }
            if (attrs_) {
                PutProp(attrs_.Get(), L"StatusInfo", Variant::FromString(L"Drag selection box to select multiple shapes..."));
            }
        }
        return S_OK;
    }

    if (!is_dragging_) {
        bool need_refresh = false;
        bool any_hot = false;
        for (size_t i = 0; i < handles_.size(); ++i) {
            if (!handles_[i].shape || GetIntProp(handles_[i].shape.Get(), L"StaticID", 0) == 0) {
                need_refresh = true;
                break;
            }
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
        if (need_refresh) {
            RefreshPageHandles();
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
            ComPtr<IDispatch> base =
                ReadStoredBaseCurve(doc_.Get(), handles_[static_cast<size_t>(hit)].shape.Get());
            if (base) {
                const auto& m = handles_[static_cast<size_t>(hit)].meta;
                double bx = 0, by = 0, bw = 0, bh = 0;
                if (SUCCEEDED(CallMethod(
                        handles_[static_cast<size_t>(hit)].shape.Get(),
                        L"GetBoundingBox",
                        {Variant::ByRefDouble(&bx), Variant::ByRefDouble(&by), Variant::ByRefDouble(&bw), Variant::ByRefDouble(&bh), Variant::FromBool(false)}))) {
                    const double cx = bx + 0.5 * bw;
                    const double cy = by + 0.5 * bh;
                    const double dx = cx - m.current_center_x;
                    const double dy = cy - m.current_center_y;
                    if (std::fabs(dx) > 1e-6 || std::fabs(dy) > 1e-6) {
                        ComPtr<IDispatch> sps = GetDispatchProp(base.Get(), L"SubPaths");
                        const int cnt = sps ? GetIntProp(sps.Get(), L"Count", 0) : 0;
                        for (int i = 1; i <= cnt; ++i) {
                            Variant sp_v;
                            if (SUCCEEDED(GetIndexedProp(sps.Get(), L"Item", Variant::FromInt(i), &sp_v)) &&
                                sp_v.ToDispatch()) {
                                CallMethod(sp_v.ToDispatch().Get(), L"Move", {Variant::FromDouble(dx), Variant::FromDouble(dy)});
                            }
                        }
                    }
                    drag_has_cached_extracted_ =
                        ClassifyCurveIntoBoundary(doc_.Get(), base.Get(), &drag_cached_extracted_);
                }
            }
        }

        if (attrs_) CallMethod(attrs_.Get(), L"CaptureMouse");
    } else {
        marquee_pending_ = true;
        marquee_moved_ = false;
        marquee_start_x_ = x;
        marquee_start_y_ = y;
        marquee_curr_x_ = x;
        marquee_curr_y_ = y;
        if (!doc_) doc_ = GetDispatchProp(app_.Get(), L"ActiveDocument");
    }
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnLButtonDownLeaveGrace(IDispatch* pt) {
    ComPtr<OutlineToolState> self_guard(this, true);
    if (marquee_pending_) {
        marquee_pending_ = false;
        is_marquee_ = true;
        marquee_moved_ = true;
        if (pt) {
            marquee_curr_x_ = GetDoubleProp(pt, L"x", marquee_start_x_);
            marquee_curr_y_ = GetDoubleProp(pt, L"y", marquee_start_y_);
        }
        if (attrs_) CallMethod(attrs_.Get(), L"CaptureMouse");
    }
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

HRESULT __stdcall OutlineToolState::OnLButtonUp(IDispatch* pt) {
    ComPtr<OutlineToolState> self_guard(this, true);
    if (is_dragging_) {
        EndDrag(true);
        return S_OK;
    }
    if (is_marquee_) {
        is_marquee_ = false;
        if (attrs_) CallMethod(attrs_.Get(), L"ReleaseMouse");
        if (marquee_curve_) CallMethod(marquee_curve_.Get(), L"Hide");

        if (marquee_moved_) {
            suppress_next_click_ = true;
            const double x1 = std::min(marquee_start_x_, marquee_curr_x_);
            const double x2 = std::max(marquee_start_x_, marquee_curr_x_);
            const double y1 = std::min(marquee_start_y_, marquee_curr_y_);
            const double y2 = std::max(marquee_start_y_, marquee_curr_y_);
            ComPtr<IDispatch> doc = doc_ ? doc_ : GetDispatchProp(app_.Get(), L"ActiveDocument");
            ComPtr<IDispatch> page = doc ? GetDispatchProp(doc.Get(), L"ActivePage") : nullptr;
            if (doc && page) {
                Variant sel_v;
                CallMethod(
                    page.Get(),
                    L"SelectShapesFromRectangle",
                    {
                        Variant::FromDouble(x1),
                        Variant::FromDouble(y1),
                        Variant::FromDouble(x2),
                        Variant::FromDouble(y2),
                        Variant::FromBool(false),
                    },
                    &sel_v);
                ComPtr<IDispatch> sel = sel_v.ToDispatch();
                if (!sel) sel = GetDispatchProp(app_.Get(), L"ActiveSelection");
                ComPtr<IDispatch> sel_shapes = sel ? GetDispatchProp(sel.Get(), L"Shapes") : nullptr;
                const int cnt = sel_shapes ? GetIntProp(sel_shapes.Get(), L"Count", 0) : 0;
                std::vector<ComPtr<IDispatch>> picked;
                picked.reserve(static_cast<size_t>(std::max(0, cnt)));
                for (int i = 1; i <= cnt; ++i) {
                    Variant sv;
                    if (SUCCEEDED(GetIndexedProp(sel_shapes.Get(), L"Item", Variant::FromInt(i), &sv)) &&
                        sv.ToDispatch()) {
                        picked.push_back(sv.ToDispatch());
                    }
                }
                if (!picked.empty()) {
                    RunOutlineWorkflowForShapes(doc.Get(), picked);
                }
            }
        }
        marquee_moved_ = false;
    } else if (marquee_pending_) {
        marquee_pending_ = false;
    }
    (void)pt;
    return S_OK;
}

HRESULT __stdcall OutlineToolState::OnLButtonDblClick(IDispatch*) {
    return S_OK;
}

bool OutlineToolState::HandleSingleClickAt(double x, double y) {
    if (!app_) return false;
    if (HitTestHandle(x, y) >= 0) return true;

    ComPtr<IDispatch> doc = GetDispatchProp(app_.Get(), L"ActiveDocument");
    if (!doc) return false;
    ComPtr<IDispatch> page = GetDispatchProp(doc.Get(), L"ActivePage");
    if (!page) return false;

    ComPtr<IDispatch> clicked = PickShapeAtPoint(doc.Get(), page.Get(), x, y);
    if (!clicked) return false;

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
        ComPtr<IDispatch> base = ReadStoredBaseCurve(doc.Get(), clicked.Get());
        if (!base) base = GetDispatchProp(clicked.Get(), L"Curve");
        if (base) {
            ExtractedBoundary classified;
            if (ClassifyCurveIntoBoundary(doc.Get(), base.Get(), &classified)) {
                sum = classified.summary;
            }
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
        return true;
    }

    std::vector<ComPtr<IDispatch>> targets;
    ComPtr<IDispatch> sel = GetDispatchProp(app_.Get(), L"ActiveSelection");
    ComPtr<IDispatch> sel_shapes = sel ? GetDispatchProp(sel.Get(), L"Shapes") : nullptr;
    if (sel_shapes && GetIntProp(sel_shapes.Get(), L"Count", 0) >= 2) {
        const int clicked_id = GetIntProp(clicked.Get(), L"StaticID", -1);
        const int sel_count = GetIntProp(sel_shapes.Get(), L"Count", 0);
        bool clicked_in_sel = false;
        for (int i = 1; i <= sel_count; ++i) {
            Variant sv;
            if (SUCCEEDED(GetIndexedProp(sel_shapes.Get(), L"Item", Variant::FromInt(i), &sv)) &&
                sv.ToDispatch()) {
                if (GetIntProp(sv.ToDispatch().Get(), L"StaticID", -2) == clicked_id) {
                    clicked_in_sel = true;
                }
                targets.push_back(sv.ToDispatch());
            }
        }
        if (!clicked_in_sel) targets.clear();
    }
    if (targets.empty()) {
        targets.push_back(clicked);
    }

    RunOutlineWorkflowForShapes(doc.Get(), targets);
    return true;
}

HRESULT __stdcall OutlineToolState::OnClick(IDispatch* pt, VARIANT_BOOL* Handled) {
    ComPtr<OutlineToolState> self_guard(this, true);
    if (Handled) *Handled = VARIANT_FALSE;
    if (!pt || !app_) return S_OK;
    if (suppress_next_click_) {
        suppress_next_click_ = false;
        if (Handled) *Handled = VARIANT_TRUE;
        return S_OK;
    }
    if (is_dragging_) {
        EndDrag(true);
        if (Handled) *Handled = VARIANT_TRUE;
        return S_OK;
    }

    const double x = GetDoubleProp(pt, L"x", 0.0);
    const double y = GetDoubleProp(pt, L"y", 0.0);
    if (HandleSingleClickAt(x, y)) {
        if (Handled) *Handled = VARIANT_TRUE;
    }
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
    ComPtr<OutlineToolState> self_guard(this, true);
    if (Handled) *Handled = VARIANT_FALSE;
    if ((KeyCode == 'Z' || KeyCode == 'Y') && (GetKeyState(VK_CONTROL) & 0x8000) != 0) {
        if (is_dragging_) EndDrag(false);
        if (is_marquee_) {
            is_marquee_ = false;
            marquee_moved_ = false;
            if (attrs_) CallMethod(attrs_.Get(), L"ReleaseMouse");
            if (marquee_curve_) CallMethod(marquee_curve_.Get(), L"Hide");
        }
        marquee_pending_ = false;
        // Return Handled=FALSE so CorelDRAW executes Undo/Redo natively
        return S_OK;
    }
    if (KeyCode == VK_ESCAPE) {
        if (is_dragging_) {
            EndDrag(false);
            if (Handled) *Handled = VARIANT_TRUE;
        } else if (is_marquee_) {
            is_marquee_ = false;
            marquee_moved_ = false;
            if (attrs_) CallMethod(attrs_.Get(), L"ReleaseMouse");
            if (marquee_curve_) CallMethod(marquee_curve_.Get(), L"Hide");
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
