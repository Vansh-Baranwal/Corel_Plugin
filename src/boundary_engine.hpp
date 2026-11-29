#pragma once

#include <string>
#include <vector>

#include "com_utils.hpp"
#include "geometry_logic.hpp"
#include "outline_dialog.hpp"

namespace corel_outline {

struct ExtractedBoundary {
    ComPtr<IDispatch> full_curve;
    ComPtr<IDispatch> outer_curve;
    ComPtr<IDispatch> inner_curve;
    BoundarySummary summary;
};

struct GeneratedOutlineResult {
    ComPtr<IDispatch> outline_shape;
    ComPtr<IDispatch> outline_curve;
    OutlineMetadata metadata;
    std::wstring error_message;
};

/**
 * Extracts vector Curve geometry non-destructively from a CorelDRAW Shape (including
 * primitives, text, curves, and groups) and classifies outer vs. inner subpaths.
 */
bool ExtractAndClassifyBoundaries(
    IDispatch* app,
    IDispatch* doc,
    IDispatch* source_shape,
    ExtractedBoundary* out);

/**
 * Computes an offset Curve from `extracted` using `params` in `doc` units,
 * automatically falling back from Curve.Contour (v17+) to Shape.CreateContour (v16).
 */
ComPtr<IDispatch> BuildOffsetCurve(
    IDispatch* app,
    IDispatch* doc,
    const ExtractedBoundary& extracted,
    const OutlineParams& params,
    std::wstring* out_error);

/**
 * Generates the separate outline-only Shape directly above `source_shape`, attaches
 * persistent metadata (`SO_Meta` + `SO_BaseCurve`), and computes its drag handle anchor.
 */
bool CreateOutlineShapeAboveSource(
    IDispatch* app,
    IDispatch* doc,
    IDispatch* source_shape,
    const OutlineParams& params,
    GeneratedOutlineResult* out);

/**
 * Extracts and classifies the merged common boundary across `shapes`
 * (welding overlapping shapes while preserving enclosed/nested holes).
 */
bool ExtractCommonMergedBoundary(
    IDispatch* app,
    IDispatch* doc,
    const std::vector<ComPtr<IDispatch>>& shapes,
    ExtractedBoundary* out);

/**
 * Creates a single common outline shape above the topmost shape in `shapes`.
 */
bool CreateCommonOutlineForShapes(
    IDispatch* app,
    IDispatch* doc,
    const std::vector<ComPtr<IDispatch>>& shapes,
    const OutlineParams& params,
    GeneratedOutlineResult* out);

/**
 * Recomputes an existing outline-tagged Shape from its stored base Curve and a new
 * offset distance (used during interactive handle drag commit).
 */
bool UpdateOutlineShapeOffset(
    IDispatch* app,
    IDispatch* doc,
    IDispatch* outline_shape,
    const OutlineMetadata& old_meta,
    double new_distance_user_units,
    OutlineMetadata* out_new_meta);

/** Builds a fast preview offset Curve from a stored outline Shape's base Curve. */
ComPtr<IDispatch> ComputePreviewCurveFromMetadata(
    IDispatch* app,
    IDispatch* doc,
    IDispatch* outline_shape,
    const OutlineMetadata& meta,
    double new_distance_user_units);

/** Reads OutlineMetadata from `shape.Properties` if the shape was created by this plugin. */
bool TryReadOutlineMetadata(IDispatch* shape, OutlineMetadata* out_meta);

/** Writes OutlineMetadata (and optional base Curve) to `shape.Properties`. */
bool WriteOutlineMetadata(
    IDispatch* shape,
    const OutlineMetadata& meta,
    IDispatch* base_curve_or_null);

/** Computes the handle anchor & outward unit normal for a Curve. */
bool ComputeCurveHandleAnchor(
    IDispatch* doc,
    IDispatch* curve,
    double* out_x,
    double* out_y,
    double* out_nx,
    double* out_ny);

/** Reads the serialized base Curve from `shape.Properties` (with source-shape fallback). */
ComPtr<IDispatch> ReadStoredBaseCurve(IDispatch* doc, IDispatch* shape);

/** Splits any Curve into classified outer/inner SubPath containers. */
bool ClassifyCurveIntoBoundary(
    IDispatch* doc,
    IDispatch* full_curve,
    ExtractedBoundary* out);

/** Converts a value using `Application.ConvertUnits`, with exact fallback. */
double AppConvertUnits(IDispatch* app, double value, int from_unit, int to_unit);

}  // namespace corel_outline
