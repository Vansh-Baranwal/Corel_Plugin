#pragma once

#include <guiddef.h>

namespace corel_outline {

// Verified from VGCoreAuto.tlb & Corel.Interop.VGCore.dll (v24.5.0.731)
// {B0580005-9AA4-44FD-9547-4F91EB757AC4}
static constexpr GUID IID_IVGAppPlugin = {
    0xB0580005, 0x9AA4, 0x44FD, {0x95, 0x47, 0x4F, 0x91, 0xEB, 0x75, 0x7A, 0xC4}};

// {B05800CF-9AA4-44FD-9547-4F91EB757AC4}
static constexpr GUID IID_IVGToolState = {
    0xB05800CF, 0x9AA4, 0x44FD, {0x95, 0x47, 0x4F, 0x91, 0xEB, 0x75, 0x7A, 0xC4}};

// {B05800C5-9AA4-44FD-9547-4F91EB757AC4}
static constexpr GUID DIID_DIVGApplicationEvents = {
    0xB05800C5, 0x9AA4, 0x44FD, {0x95, 0x47, 0x4F, 0x91, 0xEB, 0x75, 0x7A, 0xC4}};

// {B05800C6-9AA4-44FD-9547-4F91EB757AC4}
static constexpr GUID DIID_DIVGDocumentEvents = {
    0xB05800C6, 0x9AA4, 0x44FD, {0x95, 0x47, 0x4F, 0x91, 0xEB, 0x75, 0x7A, 0xC4}};

// Plugin-specific constants
inline constexpr wchar_t kPluginCommandId[] = L"CorelOutlinePlugin.ShapeOutlineTool";
inline constexpr wchar_t kPluginCommandCaption[] = L"Shape Outline";
inline constexpr wchar_t kPluginCommandTooltip[] =
    L"Generate an inner/outer outline object with an interactive distance handle";
inline constexpr wchar_t kToolStateGuid[] = L"8D74C3A2-4B19-4F55-9A61-3E0F2A7C91B0";
inline constexpr wchar_t kToolStateName[] = L"ShapeOutlineTool";
inline constexpr wchar_t kCmdCategoryPlugins[] = L"ab489730-8791-45d2-a825-b78bbe0d6a5d";
inline constexpr wchar_t kUiItemGuid[] = L"9e4f8c1a-7b2d-4c3e-8f1a-0d5b9a6c7e22";

// Shape.Properties persistence keys
inline constexpr wchar_t kPropMetaKey[] = L"ShapeOutlinePlugin_Meta_v1";
inline constexpr int kPropMetaId = 1;
inline constexpr wchar_t kPropBaseCurveKey[] = L"ShapeOutlinePlugin_BaseCurve_v1";

// DIVGApplicationEvents DispIDs
enum ApplicationEventDispId : long {
    kDispAppSelectionChange = 17,
    kDispAppStart = 18,
    kDispAppQuit = 19,
    kDispAppOnPluginCommand = 20,
    kDispAppOnUpdatePluginCommand = 21,
    kDispAppOnApplicationEvent = 22,
};

// VGCore enums (verified from Corel.Interop.VGCore.dll)
enum CdrUnit : int {
    cdrTenthMicron = 0,
    cdrInch = 1,
    cdrFoot = 2,
    cdrMillimeter = 3,
    cdrCentimeter = 4,
    cdrPixel = 5,
    cdrMile = 6,
    cdrMeter = 7,
    cdrKilometer = 8,
    cdrPoint = 14,
};

enum CdrContourDirection : int {
    cdrContourInside = 0,
    cdrContourOutside = 1,
    cdrContourToCenter = 2,
};

enum CdrContourEndCapType : int {
    cdrContourButtCap = 0,
    cdrContourRoundCap = 1,
    cdrContourSquareCap = 2,
};

enum CdrContourCornerType : int {
    cdrContourCornerBevel = 0,
    cdrContourCornerOffsetBevel = 1,
    cdrContourCornerRound = 2,
    cdrContourCornerMiteredBevel = 3,
    cdrContourCornerMiteredOffsetBevel = 4,
    cdrContourCornerMiteredRound = 5,
};

enum CdrShapeType : int {
    cdrNoShape = 0,
    cdrRectangleShape = 1,
    cdrEllipseShape = 2,
    cdrCurveShape = 3,
    cdrPolygonShape = 4,
    cdrBitmapShape = 5,
    cdrTextShape = 6,
    cdrGroupShape = 7,
    cdrSelectionShape = 8,
    cdrGuidelineShape = 9,
};

enum CdrCursorShape : int {
    cdrCursorWinArrow = 1,
    cdrCursorWinCross = 2,
    cdrCursorWinSizeAll = 6,
    cdrCursorSmallcrosshair = 301,
    cdrCursorPick = 305,
    cdrCursorNodeEdit = 306,
    cdrCursorPickOvertarget = 396,
};

enum CdrSegmentOffsetType : int {
    cdrAbsoluteSegmentOffset = 0,
    cdrRelativeSegmentOffset = 1,
    cdrParamSegmentOffset = 2,
};

enum CdrCommandCheckState : int {
    cdrCommandUnchecked = 0,
    cdrCommandChecked = 1,
};

enum CdrOnScreenCurvePenStyle : int {
    cdrOnScreenCurvePenSolid = 0,
    cdrOnScreenCurvePenDash = 1,
    cdrOnScreenCurvePenDot = 2,
};

enum CdrOnScreenTextAlign : int {
    cdrLeftOnScreenText = 0,
    cdrRightOnScreenText = 1,
    cdrCenterOnScreenText = 2,
};

enum CdrOutlineType : int {
    cdrNoOutline = 0,
    cdrOutline = 1,
    cdrEnhancedOutline = 2,
};

}  // namespace corel_outline
