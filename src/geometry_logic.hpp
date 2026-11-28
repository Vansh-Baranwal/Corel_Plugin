#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

namespace corel_outline {

enum class BoundaryMode : int {
    Both = 0,
    OuterOnly = 1,
    InnerOnly = 2,
};

enum class InnerDirection : int {
    StandardSolid = 0,    // Outer expands outward, inner holes shrink inward (solid offset)
    ExpandOutward = 1,    // Both outer and inner boundaries expand outward
};

enum class CornerChoice : int {
    Round = 0,
    Miter = 1,
    Bevel = 2,
};

struct UnitInfo {
    int cdr_unit;
    const wchar_t* label;
    const wchar_t* short_name;
    double inches_per_unit;  // Exact factor for fallback / pure math tests
};

inline const std::vector<UnitInfo>& SupportedUnits() {
    static const std::vector<UnitInfo> units = {
        {3, L"Millimeters (mm)", L"mm", 1.0 / 25.4},
        {4, L"Centimeters (cm)", L"cm", 1.0 / 2.54},
        {1, L"Inches (in)", L"in", 1.0},
        {14, L"Points (pt)", L"pt", 1.0 / 72.0},
        {5, L"Pixels (px @ 96 DPI)", L"px", 1.0 / 96.0},
        {2, L"Feet (ft)", L"ft", 12.0},
        {7, L"Meters (m)", L"m", 1.0 / 0.0254},
    };
    return units;
}

inline const UnitInfo* FindUnitByCdrId(int cdr_unit) {
    for (const auto& u : SupportedUnits()) {
        if (u.cdr_unit == cdr_unit) return &u;
    }
    return &SupportedUnits()[0];
}

inline double ConvertUnitExact(double value, int from_cdr_unit, int to_cdr_unit) {
    if (from_cdr_unit == to_cdr_unit) return value;
    const auto* from = FindUnitByCdrId(from_cdr_unit);
    const auto* to = FindUnitByCdrId(to_cdr_unit);
    const double inches = value * from->inches_per_unit;
    return inches / to->inches_per_unit;
}

struct OutlineParams {
    double distance = 3.0;  // In `unit`
    int unit = 3;           // cdrMillimeter
    BoundaryMode boundary_mode = BoundaryMode::Both;
    InnerDirection inner_direction = InnerDirection::StandardSolid;
    CornerChoice corner_choice = CornerChoice::Round;
    double outline_width_pt = 0.5;
};

struct OutlineMetadata {
    int version = 1;
    int source_static_id = 0;
    double distance = 0.0;
    int unit = 3;
    BoundaryMode boundary_mode = BoundaryMode::Both;
    InnerDirection inner_direction = InnerDirection::StandardSolid;
    CornerChoice corner_choice = CornerChoice::Round;
    double outline_width_pt = 0.5;
    double anchor_x = 0.0;
    double anchor_y = 0.0;
    double normal_x = 1.0;
    double normal_y = 0.0;
    double base_center_x = 0.0;
    double base_center_y = 0.0;
    double current_center_x = 0.0;
    double current_center_y = 0.0;
};

inline std::wstring SerializeMetadata(const OutlineMetadata& m) {
    std::wostringstream oss;
    oss.precision(10);
    oss << m.version << L'|' << m.source_static_id << L'|' << m.distance << L'|' << m.unit << L'|'
        << static_cast<int>(m.boundary_mode) << L'|' << static_cast<int>(m.inner_direction) << L'|'
        << static_cast<int>(m.corner_choice) << L'|' << m.outline_width_pt << L'|' << m.anchor_x
        << L'|' << m.anchor_y << L'|' << m.normal_x << L'|' << m.normal_y << L'|'
        << m.base_center_x << L'|' << m.base_center_y << L'|' << m.current_center_x << L'|'
        << m.current_center_y;
    return oss.str();
}

inline bool DeserializeMetadata(const std::wstring& raw, OutlineMetadata* out) {
    if (!out || raw.empty()) return false;
    std::vector<std::wstring> parts;
    std::wstringstream ss(raw);
    std::wstring item;
    while (std::getline(ss, item, L'|')) {
        parts.push_back(item);
    }
    if (parts.size() < 16) return false;
    try {
        OutlineMetadata m;
        m.version = std::stoi(parts[0]);
        m.source_static_id = std::stoi(parts[1]);
        m.distance = std::stod(parts[2]);
        m.unit = std::stoi(parts[3]);
        m.boundary_mode = static_cast<BoundaryMode>(std::stoi(parts[4]));
        m.inner_direction = static_cast<InnerDirection>(std::stoi(parts[5]));
        m.corner_choice = static_cast<CornerChoice>(std::stoi(parts[6]));
        m.outline_width_pt = std::stod(parts[7]);
        m.anchor_x = std::stod(parts[8]);
        m.anchor_y = std::stod(parts[9]);
        m.normal_x = std::stod(parts[10]);
        m.normal_y = std::stod(parts[11]);
        m.base_center_x = std::stod(parts[12]);
        m.base_center_y = std::stod(parts[13]);
        m.current_center_x = std::stod(parts[14]);
        m.current_center_y = std::stod(parts[15]);
        *out = m;
        return m.version == 1;
    } catch (...) {
        return false;
    }
}

struct SubpathBounds {
    bool closed = true;
    double left = 0.0;
    double bottom = 0.0;
    double right = 0.0;
    double top = 0.0;
    double abs_area = 0.0;

    bool CanContain(const SubpathBounds& inner, double eps = 1e-6) const {
        if (!closed) return false;
        if (abs_area <= inner.abs_area + eps) return false;
        return left <= inner.left + eps && right >= inner.right - eps &&
               bottom <= inner.bottom + eps && top >= inner.top - eps;
    }
};

enum class BoundaryRole {
    Outer,
    Inner,
};

/**
 * Classifies each subpath as Outer (even nesting depth) or Inner (odd nesting depth)
 * given bounding boxes + a containment oracle `is_inside(outer_idx, inner_idx)`.
 */
template <typename ContainmentFn>
std::vector<BoundaryRole> ClassifySubpathNesting(
    const std::vector<SubpathBounds>& subpaths,
    ContainmentFn&& is_inside) {
    const size_t n = subpaths.size();
    std::vector<BoundaryRole> roles(n, BoundaryRole::Outer);
    for (size_t i = 0; i < n; ++i) {
        if (!subpaths[i].closed) {
            roles[i] = BoundaryRole::Outer;
            continue;
        }
        int depth = 0;
        for (size_t j = 0; j < n; ++j) {
            if (i == j) continue;
            if (subpaths[j].CanContain(subpaths[i]) && is_inside(j, i)) {
                ++depth;
            }
        }
        roles[i] = (depth % 2 == 1) ? BoundaryRole::Inner : BoundaryRole::Outer;
    }
    return roles;
}

/** Projects a drag displacement onto the handle's outward unit normal. */
inline double ComputeSignedNormalProjection(
    double start_x,
    double start_y,
    double curr_x,
    double curr_y,
    double normal_x,
    double normal_y) {
    const double len = std::hypot(normal_x, normal_y);
    const double nx = (len > 1e-9) ? (normal_x / len) : 1.0;
    const double ny = (len > 1e-9) ? (normal_y / len) : 0.0;
    return (curr_x - start_x) * nx + (curr_y - start_y) * ny;
}

/** Formats live drag readout e.g. "Move: +1.50 mm  |  Offset: 4.50 mm". */
inline std::wstring FormatDragDistanceText(
    double delta_user_units,
    double total_user_units,
    const wchar_t* unit_short_name) {
    wchar_t buf[128]{};
    const wchar_t* sign = delta_user_units >= 0.0 ? L"+" : L"";
    swprintf_s(
        buf,
        L"Move: %s%.2f %s  |  Offset: %.2f %s",
        sign,
        delta_user_units,
        unit_short_name,
        total_user_units,
        unit_short_name);
    return buf;
}

}  // namespace corel_outline
