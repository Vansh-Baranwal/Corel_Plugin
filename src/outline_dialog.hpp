#pragma once

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "geometry_logic.hpp"

namespace corel_outline {

struct BoundarySummary {
    int outer_count = 0;
    int inner_count = 0;
    int open_count = 0;
    int selected_shape_count = 1;
};

/**
 * Displays a lightweight native Win32 modal dialog asking for the outline offset
 * distance, unit, boundary selection, inner direction, corner type, and stroke width.
 * Returns true if the user confirmed with OK.
 */
bool ShowOutlineInputDialog(
    HWND parent_hwnd,
    const BoundarySummary& summary,
    OutlineParams* params);

}  // namespace corel_outline
