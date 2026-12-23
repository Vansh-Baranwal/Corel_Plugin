#include "boundary_engine.hpp"

#include <objidl.h>
#include <gdiplus.h>
#include <cmath>
#include <cstdio>

#include "image_tracer.hpp"
#include "vgcore_ids.hpp"

namespace corel_outline {
namespace {

/** RAII guard that restores Application.Optimization and EventsEnabled on scope exit. */
class OptimizationGuard {
public:
    explicit OptimizationGuard(IDispatch* app) : app_(app, true) {
        if (!app_) return;
        was_opt_ = GetBoolProp(app_.Get(), L"Optimization", false);
        was_events_ = GetBoolProp(app_.Get(), L"EventsEnabled", true);
        PutProp(app_.Get(), L"Optimization", Variant::FromBool(true));
        PutProp(app_.Get(), L"EventsEnabled", Variant::FromBool(false));
    }
    ~OptimizationGuard() {
        if (!app_) return;
        PutProp(app_.Get(), L"EventsEnabled", Variant::FromBool(was_events_));
        PutProp(app_.Get(), L"Optimization", Variant::FromBool(was_opt_));
    }

private:
    ComPtr<IDispatch> app_;
    bool was_opt_ = false;
    bool was_events_ = true;
};

int MapCornerType(CornerChoice c) {
    switch (c) {
    case CornerChoice::Round:
        return cdrContourCornerRound;
    case CornerChoice::Miter:
        return cdrContourCornerMiteredBevel;
    case CornerChoice::Bevel:
        return cdrContourCornerBevel;
    }
    return cdrContourCornerRound;
}

void AppendRectSubpath(IDispatch* curve, double left, double bottom, double w, double h) {
    if (!curve || w <= 1e-6 || h <= 1e-6) return;
    Variant sp_v;
    if (FAILED(CallMethod(curve, L"CreateSubPath", {Variant::FromDouble(left), Variant::FromDouble(bottom)}, &sp_v)) ||
        !sp_v.ToDispatch()) {
        return;
    }
    ComPtr<IDispatch> sp = sp_v.ToDispatch();
    CallMethod(sp.Get(), L"AppendLineSegment", {Variant::FromDouble(left + w), Variant::FromDouble(bottom), Variant::FromBool(false)});
    CallMethod(sp.Get(), L"AppendLineSegment", {Variant::FromDouble(left + w), Variant::FromDouble(bottom + h), Variant::FromBool(false)});
    CallMethod(sp.Get(), L"AppendLineSegment", {Variant::FromDouble(left), Variant::FromDouble(bottom + h), Variant::FromBool(false)});
    PutProp(sp.Get(), L"Closed", Variant::FromBool(true));
}

void AppendBitmapShapeBoundary(IDispatch* doc, IDispatch* shape, IDispatch* target_curve) {
    if (!doc || !shape || !target_curve) return;

    double bx = 0.0, by = 0.0, bw = 0.0, bh = 0.0;
    if (FAILED(CallMethod(
            shape,
            L"GetBoundingBox",
            {
                Variant::ByRefDouble(&bx),
                Variant::ByRefDouble(&by),
                Variant::ByRefDouble(&bw),
                Variant::ByRefDouble(&bh),
                Variant::FromBool(false),
            })) ||
        bw <= 1e-6 || bh <= 1e-6) {
        return;
    }

    const int kMaxDim = 384;
    int exp_w = kMaxDim;
    int exp_h = kMaxDim;
    if (bw >= bh) {
        exp_h = (std::max)(32, static_cast<int>(std::lround((bh / bw) * kMaxDim)));
    } else {
        exp_w = (std::max)(32, static_cast<int>(std::lround((bw / bh) * kMaxDim)));
    }

    wchar_t temp_dir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp_dir);
    wchar_t tmp_png[MAX_PATH]{};
    swprintf_s(
        tmp_png,
        L"%scorel_outline_bmp_%lu_%llu.png",
        temp_dir,
        GetCurrentProcessId(),
        static_cast<unsigned long long>(GetTickCount64()));

    CallMethod(shape, L"CreateSelection");
    Variant flt_v;
    HRESULT exp_hr = CallMethod(
        doc,
        L"ExportBitmap",
        {
            Variant::FromString(tmp_png),
            Variant::FromInt(802),   // cdrPNG
            Variant::FromInt(2),     // cdrSelection
            Variant::FromInt(4),     // cdrRGBColorImage
            Variant::FromInt(exp_w),
            Variant::FromInt(exp_h),
            Variant::FromInt(72),
            Variant::FromInt(72),
            Variant::FromInt(1),     // cdrNormalAntiAliasing
            Variant::FromBool(false),
            Variant::FromBool(true), // Transparent
        },
        &flt_v);
    if (SUCCEEDED(exp_hr) && flt_v.ToDispatch()) {
        CallMethod(flt_v.ToDispatch().Get(), L"Finish");
    }

    std::vector<ImagePolygon> polygons;
    int img_w = 0;
    int img_h = 0;

    static struct GdiplusInitGuard {
        ULONG_PTR token = 0;
        bool ok = false;
        GdiplusInitGuard() {
            Gdiplus::GdiplusStartupInput input;
            ok = (Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok);
        }
        ~GdiplusInitGuard() {
            if (ok && token) Gdiplus::GdiplusShutdown(token);
        }
    } gdiplus_guard;

    if (gdiplus_guard.ok && GetFileAttributesW(tmp_png) != INVALID_FILE_ATTRIBUTES) {
        Gdiplus::Bitmap bmp(tmp_png);
        if (bmp.GetLastStatus() == Gdiplus::Ok && bmp.GetWidth() > 1 && bmp.GetHeight() > 1) {
            img_w = static_cast<int>(bmp.GetWidth());
            img_h = static_cast<int>(bmp.GetHeight());
            Gdiplus::Rect rc(0, 0, img_w, img_h);
            Gdiplus::BitmapData data{};
            if (bmp.LockBits(&rc, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &data) == Gdiplus::Ok) {
                std::vector<uint8_t> tight(static_cast<size_t>(img_w) * static_cast<size_t>(img_h) * 4);
                const auto* src = static_cast<const uint8_t*>(data.Scan0);
                for (int y = 0; y < img_h; ++y) {
                    std::memcpy(
                        tight.data() + static_cast<size_t>(y) * static_cast<size_t>(img_w) * 4,
                        src + static_cast<size_t>(y) * static_cast<size_t>(data.Stride),
                        static_cast<size_t>(img_w) * 4);
                }
                bmp.UnlockBits(&data);
                polygons = ExtractImageBoundaryPolygons(tight.data(), img_w, img_h, 1.25);
            }
        }
    }
    DeleteFileW(tmp_png);

    if (polygons.empty() || img_w <= 0 || img_h <= 0) {
        AppendRectSubpath(target_curve, bx, by, bw, bh);
        return;
    }

    for (const auto& poly : polygons) {
        if (poly.points.size() < 3) continue;
        auto to_doc_x = [&](double px) { return bx + (px / static_cast<double>(img_w)) * bw; };
        auto to_doc_y = [&](double py) {
            return by + ((static_cast<double>(img_h) - py) / static_cast<double>(img_h)) * bh;
        };

        Variant sp_v;
        if (FAILED(CallMethod(
                target_curve,
                L"CreateSubPath",
                {Variant::FromDouble(to_doc_x(poly.points[0].x)), Variant::FromDouble(to_doc_y(poly.points[0].y))},
                &sp_v)) ||
            !sp_v.ToDispatch()) {
            continue;
        }
        ComPtr<IDispatch> sp = sp_v.ToDispatch();
        for (size_t i = 1; i < poly.points.size(); ++i) {
            CallMethod(
                sp.Get(),
                L"AppendLineSegment",
                {
                    Variant::FromDouble(to_doc_x(poly.points[i].x)),
                    Variant::FromDouble(to_doc_y(poly.points[i].y)),
                    Variant::FromBool(false),
                });
        }
        PutProp(sp.Get(), L"Closed", Variant::FromBool(true));
    }
}

/** Recursively gathers curves from a Shape (including Groups, Text, and Bitmaps) into `target_curve`. */
void CollectShapeCurves(IDispatch* doc, IDispatch* shape, IDispatch* target_curve) {
    if (!shape || !target_curve) return;
    const int type = GetIntProp(shape, L"Type", cdrNoShape);
    if (type == cdrNoShape || type == cdrGuidelineShape) {
        return;
    }
    if (type == cdrBitmapShape) {
        AppendBitmapShapeBoundary(doc, shape, target_curve);
        return;
    }
    if (type == cdrGroupShape || type == cdrSelectionShape) {
        ComPtr<IDispatch> children = GetDispatchProp(shape, L"Shapes");
        if (!children) return;
        const int count = GetIntProp(children.Get(), L"Count", 0);
        for (int i = 1; i <= count; ++i) {
            Variant item_v;
            if (SUCCEEDED(GetIndexedProp(children.Get(), L"Item", Variant::FromInt(i), &item_v))) {
                ComPtr<IDispatch> child = item_v.ToDispatch();
                CollectShapeCurves(doc, child.Get(), target_curve);
            }
        }
        return;
    }

    // Prefer DisplayCurve (non-destructive for Rectangles, Ellipses, Polygons, Effects)
    ComPtr<IDispatch> crv = GetDispatchProp(shape, L"DisplayCurve");
    if (!crv) {
        crv = GetDispatchProp(shape, L"Curve");
    }
    if (crv) {
        ComPtr<IDispatch> sps = GetDispatchProp(crv.Get(), L"SubPaths");
        if (sps && GetIntProp(sps.Get(), L"Count", 0) > 0) {
            CallMethod(target_curve, L"AppendCurve", {Variant::FromDispatch(crv.Get())});
            return;
        }
    }

    // Only duplicate + ConvertToCurves on Text shapes (never Bitmaps/Guidelines/OLE)
    if (doc && type == cdrTextShape) {
        Variant dup_v;
        if (SUCCEEDED(CallMethod(shape, L"Duplicate", {}, &dup_v)) && dup_v.ToDispatch()) {
            ComPtr<IDispatch> dup = dup_v.ToDispatch();
            CallMethod(dup.Get(), L"ConvertToCurves");
            ComPtr<IDispatch> dcrv = GetDispatchProp(dup.Get(), L"DisplayCurve");
            if (!dcrv) dcrv = GetDispatchProp(dup.Get(), L"Curve");
            if (dcrv) {
                CallMethod(target_curve, L"AppendCurve", {Variant::FromDispatch(dcrv.Get())});
            }
            CallMethod(dup.Get(), L"Delete");
        }
    }
}

/** Auto-closes subpaths whose start and end nodes are coincident within tolerance. */
void NormalizeCoincidentSubpaths(IDispatch* curve) {
    if (!curve) return;
    ComPtr<IDispatch> sps = GetDispatchProp(curve, L"SubPaths");
    if (!sps) return;
    const int count = GetIntProp(sps.Get(), L"Count", 0);
    for (int i = 1; i <= count; ++i) {
        Variant sp_v;
        if (FAILED(GetIndexedProp(sps.Get(), L"Item", Variant::FromInt(i), &sp_v))) continue;
        ComPtr<IDispatch> sp = sp_v.ToDispatch();
        if (!sp || GetBoolProp(sp.Get(), L"Closed", true)) continue;
        ComPtr<IDispatch> sn = GetDispatchProp(sp.Get(), L"StartNode");
        ComPtr<IDispatch> en = GetDispatchProp(sp.Get(), L"EndNode");
        if (!sn || !en) continue;
        const double dx = GetDoubleProp(sn.Get(), L"PositionX", 0.0) - GetDoubleProp(en.Get(), L"PositionX", 1e9);
        const double dy = GetDoubleProp(sn.Get(), L"PositionY", 0.0) - GetDoubleProp(en.Get(), L"PositionY", 1e9);
        if (std::hypot(dx, dy) <= 1e-4) {
            PutProp(sp.Get(), L"Closed", Variant::FromBool(true));
        }
    }
}

bool GetSubpathBoundingBox(IDispatch* sp, SubpathBounds* out) {
    if (!sp || !out) return false;
    double x = 0.0, y = 0.0, w = 0.0, h = 0.0;
    Variant res;
    HRESULT hr = CallMethod(
        sp,
        L"GetBoundingBox",
        {
            Variant::ByRefDouble(&x),
            Variant::ByRefDouble(&y),
            Variant::ByRefDouble(&w),
            Variant::ByRefDouble(&h),
        },
        &res);
    if (FAILED(hr)) return false;
    // VGCore GetBoundingBox returns (Left, Bottom, Width, Height)
    out->left = x;
    out->right = x + w;
    out->bottom = y;
    out->top = y + h;
    out->closed = GetBoolProp(sp, L"Closed", true);
    out->abs_area = std::fabs(GetDoubleProp(sp, L"Area", 0.0));
    return true;
}

bool GetSubpathSamplePoint(IDispatch* sp, double rel_offset, double* out_x, double* out_y) {
    if (!sp || !out_x || !out_y) return false;
    double px = 0.0, py = 0.0;
    HRESULT hr = CallMethod(
        sp,
        L"GetPointPositionAt",
        {
            Variant::ByRefDouble(&px),
            Variant::ByRefDouble(&py),
            Variant::FromDouble(rel_offset),
            Variant::FromInt(cdrRelativeSegmentOffset),
        });
    if (FAILED(hr)) return false;
    *out_x = px;
    *out_y = py;
    return true;
}

bool IsSubpathPointInside(IDispatch* outer_sp, double x, double y) {
    if (!outer_sp) return false;
    Variant res;
    HRESULT hr = CallMethod(
        outer_sp,
        L"IsPointInside",
        {Variant::FromDouble(x), Variant::FromDouble(y)},
        &res);
    return SUCCEEDED(hr) && res.ToBool(false);
}

ComPtr<IDispatch> RunContourOnCurve(
    IDispatch* app,
    IDispatch* doc,
    IDispatch* curve,
    double offset_doc_units,
    int direction,
    int corner_type) {
    if (!curve) return nullptr;
    if (offset_doc_units <= 1e-9) {
        Variant copy_v;
        if (SUCCEEDED(CallMethod(curve, L"GetCopy", {}, &copy_v))) {
            return copy_v.ToDispatch();
        }
        return nullptr;
    }

    // Primary path: IVGCurve.Contour (CorelDRAW X6/X7+ through latest)
    Variant contour_v;
    HRESULT hr = CallMethod(
        curve,
        L"Contour",
        {
            Variant::FromDouble(offset_doc_units),
            Variant::FromInt(direction),
            Variant::FromInt(cdrContourRoundCap),
            Variant::FromInt(corner_type),
            Variant::FromDouble(15.0),
        },
        &contour_v);
    if (SUCCEEDED(hr)) {
        ComPtr<IDispatch> out = contour_v.ToDispatch();
        if (out) {
            Variant cleaned;
            if (SUCCEEDED(CallMethod(out.Get(), L"RemoveOverlaps", {}, &cleaned)) && cleaned.ToDispatch()) {
                return cleaned.ToDispatch();
            }
            return out;
        }
    }

    // Fallback path for CorelDRAW v16 (X6) if Curve.Contour is unavailable:
    // create a temporary scratch shape on the active layer, apply CreateContour, separate,
    // extract its Curve, and delete the temporary shapes.
    if (!doc || !app) return nullptr;
    ComPtr<IDispatch> active_layer = GetDispatchProp(doc, L"ActiveLayer");
    if (!active_layer) return nullptr;

    Variant tmp_shape_v;
    if (FAILED(CallMethod(active_layer.Get(), L"CreateCurve", {Variant::FromDispatch(curve)}, &tmp_shape_v))) {
        return nullptr;
    }
    ComPtr<IDispatch> tmp_shape = tmp_shape_v.ToDispatch();
    if (!tmp_shape) return nullptr;

    ComPtr<IDispatch> result_curve;
    Variant effect_v;
    hr = CallMethod(
        tmp_shape.Get(),
        L"CreateContour",
        {
            Variant::FromInt(direction),
            Variant::FromDouble(offset_doc_units),
            Variant::FromInt(1),
            Variant::FromInt(0),  // cdrDirectFountainFillBlend
            Variant::Missing(),
            Variant::Missing(),
            Variant::Missing(),
            Variant::FromInt(0),
            Variant::FromInt(0),
            Variant::FromInt(cdrContourRoundCap),
            Variant::FromInt(corner_type),
            Variant::FromDouble(15.0),
        },
        &effect_v);

    if (SUCCEEDED(hr)) {
        ComPtr<IDispatch> effect = effect_v.ToDispatch();
        ComPtr<IDispatch> contour_info = effect ? GetDispatchProp(effect.Get(), L"Contour") : nullptr;
        ComPtr<IDispatch> contour_group = contour_info ? GetDispatchProp(contour_info.Get(), L"ContourGroup") : nullptr;
        if (contour_group) {
            ComPtr<IDispatch> cg_shapes = GetDispatchProp(contour_group.Get(), L"Shapes");
            if (cg_shapes && GetIntProp(cg_shapes.Get(), L"Count", 0) > 0) {
                Variant first_v;
                if (SUCCEEDED(GetIndexedProp(cg_shapes.Get(), L"Item", Variant::FromInt(1), &first_v))) {
                    ComPtr<IDispatch> cshape = first_v.ToDispatch();
                    ComPtr<IDispatch> ccurve = cshape ? GetDispatchProp(cshape.Get(), L"DisplayCurve") : nullptr;
                    if (!ccurve && cshape) ccurve = GetDispatchProp(cshape.Get(), L"Curve");
                    if (ccurve) {
                        Variant copy_v;
                        if (SUCCEEDED(CallMethod(ccurve.Get(), L"GetCopy", {}, &copy_v))) {
                            result_curve = copy_v.ToDispatch();
                        }
                    }
                }
            }
        }
    }

    CallMethod(tmp_shape.Get(), L"Delete");
    return result_curve;
}

bool GetShapeBBoxCenter(IDispatch* shape, double* cx, double* cy) {
    if (!shape || !cx || !cy) return false;
    double x = 0, y = 0, w = 0, h = 0;
    if (SUCCEEDED(CallMethod(
            shape,
            L"GetBoundingBox",
            {
                Variant::ByRefDouble(&x),
                Variant::ByRefDouble(&y),
                Variant::ByRefDouble(&w),
                Variant::ByRefDouble(&h),
                Variant::FromBool(false),
            }))) {
        *cx = x + 0.5 * w;
        *cy = y + 0.5 * h;
        return true;
    }
    return false;
}

std::wstring EncodeVGCoreCurve(IDispatch* curve) {
    if (!curve) return {};
    ComPtr<IDispatch> subpaths = GetDispatchProp(curve, L"SubPaths");
    if (!subpaths) return {};
    const int sp_count = GetIntProp(subpaths.Get(), L"Count", 0);
    if (sp_count <= 0) return {};

    std::vector<SerializedSubpath> list;
    list.reserve(static_cast<size_t>(sp_count));
    for (int i = 1; i <= sp_count; ++i) {
        Variant sp_v;
        if (FAILED(GetIndexedProp(subpaths.Get(), L"Item", Variant::FromInt(i), &sp_v))) continue;
        ComPtr<IDispatch> sp = sp_v.ToDispatch();
        if (!sp) continue;

        ComPtr<IDispatch> start_node = GetDispatchProp(sp.Get(), L"StartNode");
        if (!start_node) continue;

        SerializedSubpath ssp;
        ssp.closed = GetBoolProp(sp.Get(), L"Closed", true);
        ssp.start_x = GetDoubleProp(start_node.Get(), L"PositionX", 0.0);
        ssp.start_y = GetDoubleProp(start_node.Get(), L"PositionY", 0.0);

        ComPtr<IDispatch> segs = GetDispatchProp(sp.Get(), L"Segments");
        const int seg_count = segs ? GetIntProp(segs.Get(), L"Count", 0) : 0;
        for (int s = 1; s <= seg_count; ++s) {
            Variant seg_v;
            if (FAILED(GetIndexedProp(segs.Get(), L"Item", Variant::FromInt(s), &seg_v))) continue;
            ComPtr<IDispatch> seg = seg_v.ToDispatch();
            if (!seg) continue;
            ComPtr<IDispatch> end_node = GetDispatchProp(seg.Get(), L"EndNode");
            if (!end_node) continue;

            SerializedSegment ss;
            const int st = GetIntProp(seg.Get(), L"Type", 0);
            ss.type = (st == 1) ? 1 : 0;
            ss.ex = GetDoubleProp(end_node.Get(), L"PositionX", 0.0);
            ss.ey = GetDoubleProp(end_node.Get(), L"PositionY", 0.0);
            if (ss.type == 1) {
                ss.c1x = GetDoubleProp(seg.Get(), L"StartingControlPointX", ss.ex);
                ss.c1y = GetDoubleProp(seg.Get(), L"StartingControlPointY", ss.ey);
                ss.c2x = GetDoubleProp(seg.Get(), L"EndingControlPointX", ss.ex);
                ss.c2y = GetDoubleProp(seg.Get(), L"EndingControlPointY", ss.ey);
            }
            ssp.segments.push_back(ss);
        }
        list.push_back(std::move(ssp));
    }
    return list.empty() ? std::wstring() : SerializeCurveData(list);
}

ComPtr<IDispatch> DecodeVGCoreCurve(IDispatch* doc, const std::wstring& raw) {
    if (!doc || raw.empty()) return nullptr;
    std::vector<SerializedSubpath> list;
    if (!DeserializeCurveData(raw, &list)) return nullptr;

    Variant crv_v;
    if (FAILED(CallMethod(doc, L"CreateCurve", {}, &crv_v)) || !crv_v.ToDispatch()) {
        return nullptr;
    }
    ComPtr<IDispatch> curve = crv_v.ToDispatch();

    for (const auto& ssp : list) {
        Variant sp_v;
        if (FAILED(CallMethod(
                curve.Get(), L"CreateSubPath",
                {Variant::FromDouble(ssp.start_x), Variant::FromDouble(ssp.start_y)}, &sp_v))) {
            continue;
        }
        ComPtr<IDispatch> sp = sp_v.ToDispatch();
        if (!sp) continue;

        for (size_t idx = 0; idx < ssp.segments.size(); ++idx) {
            const auto& seg = ssp.segments[idx];
            const bool is_last = (idx + 1 == ssp.segments.size());
            // When closed and final segment ends at start point, append then set Closed=true
            // (setting Closed=true merges coincident start/end nodes in VGCore).
            if (seg.type == 1) {
                CallMethod(
                    sp.Get(),
                    L"AppendCurveSegment2",
                    {
                        Variant::FromDouble(seg.ex),
                        Variant::FromDouble(seg.ey),
                        Variant::FromDouble(seg.c1x),
                        Variant::FromDouble(seg.c1y),
                        Variant::FromDouble(seg.c2x),
                        Variant::FromDouble(seg.c2y),
                        Variant::FromBool(false),
                    });
            } else {
                // Skip redundant closing line segment if Closed=true will close it cleanly
                if (ssp.closed && is_last &&
                    std::fabs(seg.ex - ssp.start_x) < 1e-6 &&
                    std::fabs(seg.ey - ssp.start_y) < 1e-6) {
                    continue;
                }
                CallMethod(
                    sp.Get(),
                    L"AppendLineSegment",
                    {
                        Variant::FromDouble(seg.ex),
                        Variant::FromDouble(seg.ey),
                        Variant::FromBool(false),
                    });
            }
        }
        if (ssp.closed) {
            PutProp(sp.Get(), L"Closed", Variant::FromBool(true));
        }
    }
    return curve;
}

}  // namespace

ComPtr<IDispatch> ReadStoredBaseCurve(IDispatch* doc, IDispatch* shape) {
    if (!doc || !shape) return nullptr;
    ComPtr<IDispatch> props = GetDispatchProp(shape, L"Properties");
    if (!props) return nullptr;

    Variant exists_v;
    if (SUCCEEDED(CallMethod(
            props.Get(),
            L"Exists",
            {Variant::FromString(kPropBaseCurveKey), Variant::FromInt(2)},
            &exists_v)) &&
        exists_v.ToBool(false)) {
        Variant str_v;
        if (SUCCEEDED(DispatchInvoke(
                props.Get(),
                DISPATCH_PROPERTYGET,
                L"Item",
                {Variant::FromString(kPropBaseCurveKey), Variant::FromInt(2)},
                &str_v))) {
            ComPtr<IDispatch> decoded = DecodeVGCoreCurve(doc, str_v.ToWString());
            if (decoded) return decoded;
        }
    }
    return nullptr;
}

double AppConvertUnits(IDispatch* app, double value, int from_unit, int to_unit) {
    if (from_unit == to_unit) return value;
    if (app) {
        Variant res;
        if (SUCCEEDED(CallMethod(
                app,
                L"ConvertUnits",
                {
                    Variant::FromDouble(value),
                    Variant::FromInt(from_unit),
                    Variant::FromInt(to_unit),
                },
                &res))) {
            return res.ToDouble(value);
        }
    }
    return ConvertUnitExact(value, from_unit, to_unit);
}

bool ClassifyCurveIntoBoundary(
    IDispatch* doc,
    IDispatch* full_curve,
    ExtractedBoundary* out) {
    if (!doc || !full_curve || !out) return false;

    Variant outer_v, inner_v;
    if (FAILED(CallMethod(doc, L"CreateCurve", {}, &outer_v)) ||
        FAILED(CallMethod(doc, L"CreateCurve", {}, &inner_v))) {
        return false;
    }

    out->full_curve = ComPtr<IDispatch>(full_curve, true);
    out->outer_curve = outer_v.ToDispatch();
    out->inner_curve = inner_v.ToDispatch();
    if (!out->outer_curve || !out->inner_curve) return false;

    ComPtr<IDispatch> subpaths = GetDispatchProp(full_curve, L"SubPaths");
    if (!subpaths) return false;

    const int sp_count = GetIntProp(subpaths.Get(), L"Count", 0);
    if (sp_count <= 0) return false;

    std::vector<ComPtr<IDispatch>> sp_objs;
    std::vector<SubpathBounds> bounds;
    sp_objs.reserve(static_cast<size_t>(sp_count));
    bounds.reserve(static_cast<size_t>(sp_count));

    for (int i = 1; i <= sp_count; ++i) {
        Variant sp_v;
        if (FAILED(GetIndexedProp(subpaths.Get(), L"Item", Variant::FromInt(i), &sp_v))) continue;
        ComPtr<IDispatch> sp = sp_v.ToDispatch();
        if (!sp) continue;
        SubpathBounds b;
        if (!GetSubpathBoundingBox(sp.Get(), &b)) continue;
        sp_objs.push_back(std::move(sp));
        bounds.push_back(b);
    }

    if (sp_objs.empty()) return false;

    auto roles = ClassifySubpathNesting(bounds, [&](size_t outer_idx, size_t inner_idx) -> bool {
        IDispatch* outer_sp = sp_objs[outer_idx].Get();
        IDispatch* inner_sp = sp_objs[inner_idx].Get();
        const auto& ib = bounds[inner_idx];
        const double cx = 0.5 * (ib.left + ib.right);
        const double cy = 0.5 * (ib.bottom + ib.top);
        if (IsSubpathPointInside(inner_sp, cx, cy) && IsSubpathPointInside(outer_sp, cx, cy)) {
            return true;
        }
        for (double t : {0.5, 0.25, 0.75, 0.1, 0.9}) {
            double px = 0.0, py = 0.0;
            if (GetSubpathSamplePoint(inner_sp, t, &px, &py) &&
                IsSubpathPointInside(outer_sp, px, py)) {
                return true;
            }
        }
        return false;
    });

    out->summary = {};
    for (size_t i = 0; i < sp_objs.size(); ++i) {
        Variant copy_v;
        if (FAILED(CallMethod(sp_objs[i].Get(), L"GetCopy", {}, &copy_v))) continue;
        ComPtr<IDispatch> sp_copy = copy_v.ToDispatch();
        if (!sp_copy) continue;

        if (!bounds[i].closed) {
            ++out->summary.open_count;
            CallMethod(out->outer_curve.Get(), L"AppendCurve", {Variant::FromDispatch(sp_copy.Get())});
            continue;
        }
        if (roles[i] == BoundaryRole::Outer) {
            ++out->summary.outer_count;
            CallMethod(out->outer_curve.Get(), L"AppendCurve", {Variant::FromDispatch(sp_copy.Get())});
        } else {
            ++out->summary.inner_count;
            CallMethod(out->inner_curve.Get(), L"AppendCurve", {Variant::FromDispatch(sp_copy.Get())});
        }
    }
    return (out->summary.outer_count + out->summary.inner_count + out->summary.open_count) > 0;
}

bool ExtractAndClassifyBoundaries(
    IDispatch* app,
    IDispatch* doc,
    IDispatch* source_shape,
    ExtractedBoundary* out) {
    if (!app || !doc || !source_shape || !out) return false;

    Variant full_v;
    if (FAILED(CallMethod(doc, L"CreateCurve", {}, &full_v))) return false;
    ComPtr<IDispatch> full_curve = full_v.ToDispatch();
    if (!full_curve) return false;

    CollectShapeCurves(doc, source_shape, full_curve.Get());
    NormalizeCoincidentSubpaths(full_curve.Get());
    return ClassifyCurveIntoBoundary(doc, full_curve.Get(), out);
}

ComPtr<IDispatch> BuildOffsetCurve(
    IDispatch* app,
    IDispatch* doc,
    const ExtractedBoundary& extracted,
    const OutlineParams& params,
    std::wstring* out_error) {
    const int doc_unit = GetIntProp(doc, L"Unit", cdrInch);
    const double signed_doc_offset = AppConvertUnits(app, params.distance, params.unit, doc_unit);
    const double abs_doc_offset = std::fabs(signed_doc_offset);
    const bool positive = (signed_doc_offset >= 0.0);
    const int corner_type = MapCornerType(params.corner_choice);

    Variant res_v;
    if (FAILED(CallMethod(doc, L"CreateCurve", {}, &res_v))) {
        if (out_error) *out_error = L"Failed to allocate result Curve.";
        return nullptr;
    }
    ComPtr<IDispatch> result_curve = res_v.ToDispatch();
    if (!result_curve) return nullptr;

    const bool want_outer = (params.boundary_mode != BoundaryMode::InnerOnly) &&
                            (extracted.summary.outer_count > 0 || extracted.summary.open_count > 0);
    const bool want_inner = (params.boundary_mode != BoundaryMode::OuterOnly) &&
                            (extracted.summary.inner_count > 0);

    if (params.boundary_mode == BoundaryMode::InnerOnly && extracted.summary.inner_count == 0) {
        if (out_error) *out_error = L"No inner boundary (hole) was detected on this object.";
        return nullptr;
    }

    if (want_outer) {
        const int dir = positive ? cdrContourOutside : cdrContourInside;
        ComPtr<IDispatch> outer_res =
            RunContourOnCurve(app, doc, extracted.outer_curve.Get(), abs_doc_offset, dir, corner_type);
        if (outer_res) {
            CallMethod(result_curve.Get(), L"AppendCurve", {Variant::FromDispatch(outer_res.Get())});
        }
    }

    if (want_inner) {
        int dir = cdrContourInside;
        if (params.inner_direction == InnerDirection::StandardSolid) {
            dir = positive ? cdrContourInside : cdrContourOutside;
        } else {
            dir = positive ? cdrContourOutside : cdrContourInside;
        }
        ComPtr<IDispatch> inner_res =
            RunContourOnCurve(app, doc, extracted.inner_curve.Get(), abs_doc_offset, dir, corner_type);
        if (inner_res) {
            CallMethod(result_curve.Get(), L"AppendCurve", {Variant::FromDispatch(inner_res.Get())});
        }
    }

    ComPtr<IDispatch> subpaths = GetDispatchProp(result_curve.Get(), L"SubPaths");
    if (!subpaths || GetIntProp(subpaths.Get(), L"Count", 0) <= 0) {
        if (out_error) {
            *out_error = L"The requested offset collapsed all boundaries. Try a smaller distance.";
        }
        return nullptr;
    }

    Variant welded;
    if (SUCCEEDED(CallMethod(result_curve.Get(), L"RemoveOverlaps", {}, &welded)) && welded.ToDispatch()) {
        return welded.ToDispatch();
    }
    return result_curve;
}

bool ComputeCurveHandleAnchor(
    IDispatch* doc,
    IDispatch* curve,
    double* out_x,
    double* out_y,
    double* out_nx,
    double* out_ny) {
    if (!curve || !out_x || !out_y || !out_nx || !out_ny) return false;
    ComPtr<IDispatch> subpaths = GetDispatchProp(curve, L"SubPaths");
    if (!subpaths || GetIntProp(subpaths.Get(), L"Count", 0) <= 0) return false;

    // Choose the outer-most subpath with largest area for the primary drag handle
    const int count = GetIntProp(subpaths.Get(), L"Count", 0);
    ComPtr<IDispatch> best_sp;
    double best_area = -1.0;
    for (int i = 1; i <= count; ++i) {
        Variant sp_v;
        if (FAILED(GetIndexedProp(subpaths.Get(), L"Item", Variant::FromInt(i), &sp_v))) continue;
        ComPtr<IDispatch> sp = sp_v.ToDispatch();
        if (!sp) continue;
        double a = std::fabs(GetDoubleProp(sp.Get(), L"Area", 0.0));
        if (!best_sp || a > best_area) {
            best_area = a;
            best_sp = sp;
        }
    }
    if (!best_sp) return false;

    double px = 0.0, py = 0.0;
    if (FAILED(CallMethod(
            best_sp.Get(),
            L"GetPointPositionAt",
            {
                Variant::ByRefDouble(&px),
                Variant::ByRefDouble(&py),
                Variant::FromDouble(0.0),
                Variant::FromInt(cdrRelativeSegmentOffset),
            }))) {
        return false;
    }

    double nx = 1.0, ny = 0.0;
    Variant vec_v;
    if (SUCCEEDED(CallMethod(
            best_sp.Get(),
            L"GetPerpendicularVectorAt",
            {
                Variant::FromDouble(0.0),
                Variant::FromInt(cdrRelativeSegmentOffset),
                Variant::FromBool(true),
            },
            &vec_v))) {
        ComPtr<IDispatch> vec = vec_v.ToDispatch();
        if (vec) {
            nx = GetDoubleProp(vec.Get(), L"x", 1.0);
            ny = GetDoubleProp(vec.Get(), L"y", 0.0);
        }
    }

    const double nlen = std::hypot(nx, ny);
    if (nlen > 1e-9) {
        nx /= nlen;
        ny /= nlen;
    } else {
        nx = 1.0;
        ny = 0.0;
    }

    // Ensure normal points strictly OUTWARD from the subpath
    SubpathBounds b;
    if (GetSubpathBoundingBox(best_sp.Get(), &b)) {
        const double probe = std::max(1e-4, 0.005 * std::max(b.right - b.left, b.top - b.bottom));
        if (IsSubpathPointInside(best_sp.Get(), px + nx * probe, py + ny * probe)) {
            nx = -nx;
            ny = -ny;
        }
    }

    (void)doc;
    *out_x = px;
    *out_y = py;
    *out_nx = nx;
    *out_ny = ny;
    return true;
}

bool WriteOutlineMetadata(
    IDispatch* shape,
    const OutlineMetadata& meta,
    IDispatch* base_curve_or_null) {
    if (!shape) return false;
    ComPtr<IDispatch> props = GetDispatchProp(shape, L"Properties");
    if (!props) return false;

    const std::wstring encoded = SerializeMetadata(meta);
    HRESULT hr = DispatchInvoke(
        props.Get(),
        DISPATCH_PROPERTYPUT,
        L"Item",
        {Variant::FromString(kPropMetaKey), Variant::FromInt(kPropMetaId), Variant::FromString(encoded)});
    if (FAILED(hr)) return false;

    if (base_curve_or_null) {
        const std::wstring encoded_crv = EncodeVGCoreCurve(base_curve_or_null);
        if (!encoded_crv.empty()) {
            DispatchInvoke(
                props.Get(),
                DISPATCH_PROPERTYPUT,
                L"Item",
                {
                    Variant::FromString(kPropBaseCurveKey),
                    Variant::FromInt(2),
                    Variant::FromString(encoded_crv),
                });
        }
    }
    return true;
}

bool TryReadOutlineMetadata(IDispatch* shape, OutlineMetadata* out_meta) {
    if (!shape || !out_meta) return false;
    ComPtr<IDispatch> props = GetDispatchProp(shape, L"Properties");
    if (!props) return false;

    Variant exists_v;
    if (FAILED(CallMethod(
            props.Get(),
            L"Exists",
            {Variant::FromString(kPropMetaKey), Variant::FromInt(kPropMetaId)},
            &exists_v)) ||
        !exists_v.ToBool(false)) {
        return false;
    }

    Variant item_v;
    if (FAILED(DispatchInvoke(
            props.Get(),
            DISPATCH_PROPERTYGET,
            L"Item",
            {Variant::FromString(kPropMetaKey), Variant::FromInt(kPropMetaId)},
            &item_v))) {
        return false;
    }

    return DeserializeMetadata(item_v.ToWString(), out_meta);
}

bool FinalizeOutlineShapeFromExtracted(
    IDispatch* app,
    IDispatch* doc,
    IDispatch* ref_shape,
    const ExtractedBoundary& extracted,
    const OutlineParams& params,
    const wchar_t* undo_label,
    GeneratedOutlineResult* out) {
    ComPtr<IDispatch> new_shape;
    ComPtr<IDispatch> offset_curve;
    OutlineMetadata meta;
    {
        OptimizationGuard opt(app);
        CallMethod(doc, L"BeginCommandGroup", {Variant::FromString(undo_label)});

        std::wstring err;
        offset_curve = BuildOffsetCurve(app, doc, extracted, params, &err);
        if (!offset_curve) {
            CallMethod(doc, L"EndCommandGroup");
            out->error_message = err.empty() ? L"Failed to compute shape outline." : err;
            return false;
        }

        ComPtr<IDispatch> layer = GetDispatchProp(ref_shape, L"Layer");
        if (!layer) layer = GetDispatchProp(doc, L"ActiveLayer");
        if (!layer) {
            CallMethod(doc, L"EndCommandGroup");
            out->error_message = L"No active layer available.";
            return false;
        }

        Variant new_shape_v;
        if (FAILED(CallMethod(layer.Get(), L"CreateCurve", {Variant::FromDispatch(offset_curve.Get())}, &new_shape_v))) {
            CallMethod(doc, L"EndCommandGroup");
            out->error_message = L"Failed to create outline shape on layer.";
            return false;
        }
        new_shape = new_shape_v.ToDispatch();
        if (!new_shape) {
            CallMethod(doc, L"EndCommandGroup");
            out->error_message = L"Created outline shape reference was null.";
            return false;
        }

        // Ensure outline-only appearance (No Fill + crisp stroke)
        ComPtr<IDispatch> fill = GetDispatchProp(new_shape.Get(), L"Fill");
        if (fill) CallMethod(fill.Get(), L"ApplyNoFill");

        ComPtr<IDispatch> outline = GetDispatchProp(new_shape.Get(), L"Outline");
        if (outline) {
            const int doc_unit = GetIntProp(doc, L"Unit", cdrInch);
            const double stroke_doc = AppConvertUnits(app, params.outline_width_pt, cdrPoint, doc_unit);
            PutProp(outline.Get(), L"Type", Variant::FromInt(cdrOutline));
            PutProp(outline.Get(), L"Width", Variant::FromDouble(stroke_doc));

            // Inherit source outline color if source has one; else use black
            ComPtr<IDispatch> src_outline = GetDispatchProp(ref_shape, L"Outline");
            bool copied_color = false;
            if (src_outline && GetIntProp(src_outline.Get(), L"Type", cdrNoOutline) != cdrNoOutline) {
                ComPtr<IDispatch> src_clr = GetDispatchProp(src_outline.Get(), L"Color");
                if (src_clr) {
                    PutProp(outline.Get(), L"Color", Variant::FromDispatch(src_clr.Get()));
                    copied_color = true;
                }
            }
            if (!copied_color) {
                Variant clr_v;
                if (SUCCEEDED(CallMethod(
                        app, L"CreateRGBColor",
                        {Variant::FromInt(0), Variant::FromInt(0), Variant::FromInt(0)}, &clr_v))) {
                    PutProp(outline.Get(), L"Color", clr_v);
                }
            }
        }

        // Place new outline shape directly above the source object
        CallMethod(new_shape.Get(), L"OrderFrontOf", {Variant::FromDispatch(ref_shape)});
        PutProp(new_shape.Get(), L"Name", Variant::FromString(L"Shape Outline"));

        meta.source_static_id = GetIntProp(ref_shape, L"StaticID", 0);
        meta.distance = params.distance;
        meta.unit = params.unit;
        meta.boundary_mode = params.boundary_mode;
        meta.inner_direction = params.inner_direction;
        meta.corner_choice = params.corner_choice;
        meta.outline_width_pt = params.outline_width_pt;
        ComputeCurveHandleAnchor(
            doc, offset_curve.Get(), &meta.anchor_x, &meta.anchor_y, &meta.normal_x, &meta.normal_y);
        GetShapeBBoxCenter(ref_shape, &meta.base_center_x, &meta.base_center_y);
        GetShapeBBoxCenter(new_shape.Get(), &meta.current_center_x, &meta.current_center_y);

        WriteOutlineMetadata(new_shape.Get(), meta, extracted.full_curve.Get());
        CallMethod(doc, L"EndCommandGroup");
    }

    // Select after OptimizationGuard restores EventsEnabled=true
    CallMethod(new_shape.Get(), L"CreateSelection");

    out->outline_shape = new_shape;
    out->outline_curve = offset_curve;
    out->metadata = meta;
    return true;
}

bool CreateOutlineShapeAboveSource(
    IDispatch* app,
    IDispatch* doc,
    IDispatch* source_shape,
    const OutlineParams& params,
    GeneratedOutlineResult* out) {
    if (!app || !doc || !source_shape || !out) return false;

    ExtractedBoundary extracted;
    if (!ExtractAndClassifyBoundaries(app, doc, source_shape, &extracted)) {
        out->error_message = L"Selected object does not contain convertible vector geometry.";
        return false;
    }
    return FinalizeOutlineShapeFromExtracted(
        app, doc, source_shape, extracted, params, L"Generate Shape Outline", out);
}

bool ExtractCommonMergedBoundary(
    IDispatch* app,
    IDispatch* doc,
    const std::vector<ComPtr<IDispatch>>& shapes,
    ExtractedBoundary* out) {
    if (!app || !doc || shapes.empty() || !out) return false;
    if (shapes.size() == 1) {
        return ExtractAndClassifyBoundaries(app, doc, shapes[0].Get(), out);
    }

    ComPtr<IDispatch> layer = GetDispatchProp(shapes[0].Get(), L"Layer");
    if (!layer) layer = GetDispatchProp(doc, L"ActiveLayer");
    if (!layer) return false;

    OptimizationGuard opt(app);
    std::vector<ComPtr<IDispatch>> orig_curves;
    ComPtr<IDispatch> welded_shape;

    for (const auto& sh : shapes) {
        if (!sh) continue;
        Variant cv;
        if (FAILED(CallMethod(doc, L"CreateCurve", {}, &cv)) || !cv.ToDispatch()) continue;
        ComPtr<IDispatch> crv = cv.ToDispatch();
        CollectShapeCurves(doc, sh.Get(), crv.Get());
        NormalizeCoincidentSubpaths(crv.Get());
        ComPtr<IDispatch> sps = GetDispatchProp(crv.Get(), L"SubPaths");
        if (!sps || GetIntProp(sps.Get(), L"Count", 0) <= 0) continue;

        orig_curves.push_back(crv);

        Variant tmp_v;
        if (FAILED(CallMethod(layer.Get(), L"CreateCurve", {Variant::FromDispatch(crv.Get())}, &tmp_v)) ||
            !tmp_v.ToDispatch()) {
            continue;
        }
        ComPtr<IDispatch> tmp_sh = tmp_v.ToDispatch();
        ComPtr<IDispatch> fill = GetDispatchProp(tmp_sh.Get(), L"Fill");
        if (fill) {
            Variant clr_v;
            if (SUCCEEDED(CallMethod(app, L"CreateRGBColor", {Variant::FromInt(0), Variant::FromInt(0), Variant::FromInt(0)}, &clr_v))) {
                CallMethod(fill.Get(), L"ApplyUniformFill", {clr_v});
            }
        }

        if (!welded_shape) {
            welded_shape = tmp_sh;
        } else {
            // Pass LeaveSource=true, LeaveTarget=true so neither shape becomes a dangling
            // deleted COM object if Weld fails on open/degenerate curves.
            Variant w_v;
            if (SUCCEEDED(CallMethod(
                    welded_shape.Get(),
                    L"Weld",
                    {Variant::FromDispatch(tmp_sh.Get()), Variant::FromBool(true), Variant::FromBool(true)},
                    &w_v)) &&
                w_v.ToDispatch()) {
                CallMethod(welded_shape.Get(), L"Delete");
                CallMethod(tmp_sh.Get(), L"Delete");
                welded_shape = w_v.ToDispatch();
            } else {
                ComPtr<IDispatch> wcrv = GetDispatchProp(welded_shape.Get(), L"Curve");
                if (wcrv) {
                    CallMethod(wcrv.Get(), L"AppendCurve", {Variant::FromDispatch(crv.Get())});
                }
                CallMethod(tmp_sh.Get(), L"Delete");
            }
        }
    }

    if (!welded_shape) return false;

    ComPtr<IDispatch> welded_fill = GetDispatchProp(welded_shape.Get(), L"Fill");
    if (welded_fill) CallMethod(welded_fill.Get(), L"ApplyNoFill");

    ComPtr<IDispatch> welded_curve = GetDispatchProp(welded_shape.Get(), L"Curve");
    if (!welded_curve) {
        CallMethod(welded_shape.Get(), L"Delete");
        return false;
    }

    // Collect welded outer subpaths to preserve strictly-nested non-touching inner shapes
    ComPtr<IDispatch> w_sps = GetDispatchProp(welded_curve.Get(), L"SubPaths");
    const int w_cnt = w_sps ? GetIntProp(w_sps.Get(), L"Count", 0) : 0;
    std::vector<ComPtr<IDispatch>> welded_sp_objs;
    std::vector<SubpathBounds> welded_bounds;
    for (int i = 1; i <= w_cnt; ++i) {
        Variant sp_v;
        if (SUCCEEDED(GetIndexedProp(w_sps.Get(), L"Item", Variant::FromInt(i), &sp_v)) && sp_v.ToDispatch()) {
            SubpathBounds b;
            if (GetSubpathBoundingBox(sp_v.ToDispatch().Get(), &b)) {
                welded_sp_objs.push_back(sp_v.ToDispatch());
                welded_bounds.push_back(b);
            }
        }
    }

    Variant merged_v;
    if (FAILED(CallMethod(welded_curve.Get(), L"GetCopy", {}, &merged_v)) || !merged_v.ToDispatch()) {
        CallMethod(welded_shape.Get(), L"Delete");
        return false;
    }
    ComPtr<IDispatch> merged_curve = merged_v.ToDispatch();

    for (const auto& ocrv : orig_curves) {
        ComPtr<IDispatch> osps = GetDispatchProp(ocrv.Get(), L"SubPaths");
        const int ocnt = osps ? GetIntProp(osps.Get(), L"Count", 0) : 0;
        for (int i = 1; i <= ocnt; ++i) {
            Variant sp_v;
            if (FAILED(GetIndexedProp(osps.Get(), L"Item", Variant::FromInt(i), &sp_v)) || !sp_v.ToDispatch()) {
                continue;
            }
            ComPtr<IDispatch> osp = sp_v.ToDispatch();
            SubpathBounds ob;
            if (!GetSubpathBoundingBox(osp.Get(), &ob) || !ob.closed) continue;

            bool strictly_inside_welded = false;
            for (size_t w = 0; w < welded_sp_objs.size(); ++w) {
                if (!welded_bounds[w].CanContain(ob, 1e-4)) continue;
                bool all_inside_not_on_stroke = true;
                for (double t : {0.0, 0.25, 0.5, 0.75}) {
                    double px = 0.0, py = 0.0;
                    if (!GetSubpathSamplePoint(osp.Get(), t, &px, &py) ||
                        !IsSubpathPointInside(welded_sp_objs[w].Get(), px, py)) {
                        all_inside_not_on_stroke = false;
                        break;
                    }
                    Variant on_v;
                    if (SUCCEEDED(CallMethod(
                            welded_shape.Get(), L"IsOnShape",
                            {Variant::FromDouble(px), Variant::FromDouble(py), Variant::FromDouble(1e-3)},
                            &on_v)) &&
                        on_v.ToInt(0) != 0) {
                        all_inside_not_on_stroke = false;
                        break;
                    }
                }
                if (all_inside_not_on_stroke) {
                    strictly_inside_welded = true;
                    break;
                }
            }

            if (strictly_inside_welded) {
                Variant sp_copy_v;
                if (SUCCEEDED(CallMethod(osp.Get(), L"GetCopy", {}, &sp_copy_v)) && sp_copy_v.ToDispatch()) {
                    CallMethod(merged_curve.Get(), L"AppendCurve", {Variant::FromDispatch(sp_copy_v.ToDispatch().Get())});
                }
            }
        }
    }

    CallMethod(welded_shape.Get(), L"Delete");
    return ClassifyCurveIntoBoundary(doc, merged_curve.Get(), out);
}

bool CreateCommonOutlineForShapes(
    IDispatch* app,
    IDispatch* doc,
    const std::vector<ComPtr<IDispatch>>& shapes,
    const OutlineParams& params,
    GeneratedOutlineResult* out) {
    if (!app || !doc || shapes.empty() || !out) return false;
    CallMethod(doc, L"BeginCommandGroup", {Variant::FromString(L"Generate Common Shape Outline")});
    ExtractedBoundary extracted;
    if (!ExtractCommonMergedBoundary(app, doc, shapes, &extracted)) {
        CallMethod(doc, L"EndCommandGroup");
        out->error_message = L"Selected objects do not contain convertible vector geometry.";
        return false;
    }
    const bool ok = FinalizeOutlineShapeFromExtracted(
        app, doc, shapes[0].Get(), extracted, params, L"Generate Common Shape Outline", out);
    CallMethod(doc, L"EndCommandGroup");
    return ok;
}

ComPtr<IDispatch> ComputePreviewCurveFromMetadata(
    IDispatch* app,
    IDispatch* doc,
    IDispatch* outline_shape,
    const OutlineMetadata& meta,
    double new_distance_user_units) {
    if (!app || !doc || !outline_shape) return nullptr;

    ComPtr<IDispatch> base_curve = ReadStoredBaseCurve(doc, outline_shape);
    if (!base_curve) return nullptr;

    // If the user moved the outline shape since creation/last update, align base_curve delta
    double now_cx = 0.0, now_cy = 0.0;
    if (GetShapeBBoxCenter(outline_shape, &now_cx, &now_cy)) {
        const double dx = now_cx - meta.current_center_x;
        const double dy = now_cy - meta.current_center_y;
        if (std::fabs(dx) > 1e-6 || std::fabs(dy) > 1e-6) {
            ComPtr<IDispatch> sps = GetDispatchProp(base_curve.Get(), L"SubPaths");
            const int cnt = sps ? GetIntProp(sps.Get(), L"Count", 0) : 0;
            for (int i = 1; i <= cnt; ++i) {
                Variant sp_v;
                if (SUCCEEDED(GetIndexedProp(sps.Get(), L"Item", Variant::FromInt(i), &sp_v)) &&
                    sp_v.ToDispatch()) {
                    CallMethod(sp_v.ToDispatch().Get(), L"Move", {Variant::FromDouble(dx), Variant::FromDouble(dy)});
                }
            }
        }
    }

    ExtractedBoundary extracted;
    if (!ClassifyCurveIntoBoundary(doc, base_curve.Get(), &extracted)) return nullptr;

    OutlineParams p;
    p.distance = new_distance_user_units;
    p.unit = meta.unit;
    p.boundary_mode = meta.boundary_mode;
    p.inner_direction = meta.inner_direction;
    p.corner_choice = meta.corner_choice;
    p.outline_width_pt = meta.outline_width_pt;
    return BuildOffsetCurve(app, doc, extracted, p, nullptr);
}

bool UpdateOutlineShapeOffset(
    IDispatch* app,
    IDispatch* doc,
    IDispatch* outline_shape,
    const OutlineMetadata& old_meta,
    double new_distance_user_units,
    OutlineMetadata* out_new_meta) {
    if (!app || !doc || !outline_shape) return false;

    OptimizationGuard opt(app);
    ComPtr<IDispatch> new_curve =
        ComputePreviewCurveFromMetadata(app, doc, outline_shape, old_meta, new_distance_user_units);
    if (!new_curve) return false;

    CallMethod(doc, L"BeginCommandGroup", {Variant::FromString(L"Adjust Shape Outline")});

    // Preserve translation of base_curve if shape was moved
    ComPtr<IDispatch> base_curve = ReadStoredBaseCurve(doc, outline_shape);
    double now_cx = 0.0, now_cy = 0.0;
    if (base_curve && GetShapeBBoxCenter(outline_shape, &now_cx, &now_cy)) {
        const double dx = now_cx - old_meta.current_center_x;
        const double dy = now_cy - old_meta.current_center_y;
        if (std::fabs(dx) > 1e-6 || std::fabs(dy) > 1e-6) {
            ComPtr<IDispatch> sps = GetDispatchProp(base_curve.Get(), L"SubPaths");
            const int cnt = sps ? GetIntProp(sps.Get(), L"Count", 0) : 0;
            for (int i = 1; i <= cnt; ++i) {
                Variant sp_v;
                if (SUCCEEDED(GetIndexedProp(sps.Get(), L"Item", Variant::FromInt(i), &sp_v)) &&
                    sp_v.ToDispatch()) {
                    CallMethod(sp_v.ToDispatch().Get(), L"Move", {Variant::FromDouble(dx), Variant::FromDouble(dy)});
                }
            }
        }
    }

    ComPtr<IDispatch> dst_curve = GetDispatchProp(outline_shape, L"Curve");
    if (!dst_curve) {
        CallMethod(outline_shape, L"ConvertToCurves");
        dst_curve = GetDispatchProp(outline_shape, L"Curve");
    }
    HRESULT hr = dst_curve
        ? CallMethod(dst_curve.Get(), L"CopyAssign", {Variant::FromDispatch(new_curve.Get())})
        : E_FAIL;
    if (FAILED(hr)) {
        CallMethod(doc, L"EndCommandGroup");
        return false;
    }

    OutlineMetadata updated = old_meta;
    updated.distance = new_distance_user_units;
    ComputeCurveHandleAnchor(
        doc, new_curve.Get(), &updated.anchor_x, &updated.anchor_y, &updated.normal_x, &updated.normal_y);
    GetShapeBBoxCenter(outline_shape, &updated.current_center_x, &updated.current_center_y);
    WriteOutlineMetadata(outline_shape, updated, base_curve.Get());

    CallMethod(doc, L"EndCommandGroup");
    if (out_new_meta) *out_new_meta = updated;
    return true;
}

}  // namespace corel_outline
