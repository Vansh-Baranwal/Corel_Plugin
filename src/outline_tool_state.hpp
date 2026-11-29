#pragma once

#include <atomic>
#include <vector>

#include "boundary_engine.hpp"
#include "com_utils.hpp"
#include "geometry_logic.hpp"
#include "vgcore_ids.hpp"

namespace corel_outline {

// Raw COM dual interface matching VGCoreAuto.tlb IVGToolState ({B05800CF-9AA4-44FD-9547-4F91EB757AC4})
struct __declspec(novtable) IVGToolStateRaw : public IDispatch {
    virtual HRESULT __stdcall OnStartState(IDispatch* StateAttributes) = 0;
    virtual HRESULT __stdcall OnExitState() = 0;
    virtual HRESULT __stdcall OnMouseMove(IDispatch* pt) = 0;
    virtual HRESULT __stdcall OnLButtonDown(IDispatch* pt) = 0;
    virtual HRESULT __stdcall OnLButtonDownLeaveGrace(IDispatch* pt) = 0;
    virtual HRESULT __stdcall OnLButtonUp(IDispatch* pt) = 0;
    virtual HRESULT __stdcall OnLButtonDblClick(IDispatch* pt) = 0;
    virtual HRESULT __stdcall OnClick(IDispatch* pt, VARIANT_BOOL* Handled) = 0;
    virtual HRESULT __stdcall OnRButtonDown(IDispatch* pt, VARIANT_BOOL* Handled) = 0;
    virtual HRESULT __stdcall OnRButtonUp(IDispatch* pt, VARIANT_BOOL* Handled) = 0;
    virtual HRESULT __stdcall OnKeyDown(LONG KeyCode, VARIANT_BOOL* Handled) = 0;
    virtual HRESULT __stdcall OnKeyUp(LONG KeyCode, VARIANT_BOOL* Handled) = 0;
    virtual HRESULT __stdcall OnDelete(VARIANT_BOOL* Handled) = 0;
    virtual HRESULT __stdcall OnAbort() = 0;
    virtual HRESULT __stdcall OnCommit(IDispatch* pt) = 0;
    virtual HRESULT __stdcall OnSnapMouse(IDispatch* pt, VARIANT_BOOL* Handled) = 0;
    virtual HRESULT __stdcall OnTimer(LONG TimerId, LONG TimeEllapsed) = 0;
    virtual HRESULT __stdcall get_IsDrawing(VARIANT_BOOL* pVal) = 0;
};

struct ActiveHandleEntry {
    ComPtr<IDispatch> shape;
    ComPtr<IDispatch> on_screen_handle;
    OutlineMetadata meta;
};

class OutlineToolState final : public IVGToolStateRaw {
public:
    explicit OutlineToolState(IDispatch* app);
    ~OutlineToolState();

    // IUnknown
    HRESULT __stdcall QueryInterface(REFIID riid, void** ppv) override;
    ULONG __stdcall AddRef() override;
    ULONG __stdcall Release() override;

    // IDispatch
    HRESULT __stdcall GetTypeInfoCount(UINT* pctinfo) override;
    HRESULT __stdcall GetTypeInfo(UINT iTInfo, LCID lcid, ITypeInfo** ppTInfo) override;
    HRESULT __stdcall GetIDsOfNames(
        REFIID riid, LPOLESTR* rgszNames, UINT cNames, LCID lcid, DISPID* rgDispId) override;
    HRESULT __stdcall Invoke(
        DISPID dispIdMember, REFIID riid, LCID lcid, WORD wFlags, DISPPARAMS* pDispParams,
        VARIANT* pVarResult, EXCEPINFO* pExcepInfo, UINT* puArgErr) override;

    // IVGToolStateRaw
    HRESULT __stdcall OnStartState(IDispatch* StateAttributes) override;
    HRESULT __stdcall OnExitState() override;
    HRESULT __stdcall OnMouseMove(IDispatch* pt) override;
    HRESULT __stdcall OnLButtonDown(IDispatch* pt) override;
    HRESULT __stdcall OnLButtonDownLeaveGrace(IDispatch* pt) override;
    HRESULT __stdcall OnLButtonUp(IDispatch* pt) override;
    HRESULT __stdcall OnLButtonDblClick(IDispatch* pt) override;
    HRESULT __stdcall OnClick(IDispatch* pt, VARIANT_BOOL* Handled) override;
    HRESULT __stdcall OnRButtonDown(IDispatch* pt, VARIANT_BOOL* Handled) override;
    HRESULT __stdcall OnRButtonUp(IDispatch* pt, VARIANT_BOOL* Handled) override;
    HRESULT __stdcall OnKeyDown(LONG KeyCode, VARIANT_BOOL* Handled) override;
    HRESULT __stdcall OnKeyUp(LONG KeyCode, VARIANT_BOOL* Handled) override;
    HRESULT __stdcall OnDelete(VARIANT_BOOL* Handled) override;
    HRESULT __stdcall OnAbort() override;
    HRESULT __stdcall OnCommit(IDispatch* pt) override;
    HRESULT __stdcall OnSnapMouse(IDispatch* pt, VARIANT_BOOL* Handled) override;
    HRESULT __stdcall OnTimer(LONG TimerId, LONG TimeEllapsed) override;
    HRESULT __stdcall get_IsDrawing(VARIANT_BOOL* pVal) override;

    /** Refreshes on-screen handles for all outline-tagged shapes on the active page. */
    void RefreshPageHandles();

    /** Runs the click-and-create workflow on `source_shape` directly (also used for v16 fallback). */
    bool RunOutlineWorkflowForShape(IDispatch* doc, IDispatch* source_shape);

    /** Runs the workflow for 1 or more selected shapes (supporting Separate vs Common boundary). */
    bool RunOutlineWorkflowForShapes(IDispatch* doc, const std::vector<ComPtr<IDispatch>>& shapes);

private:
    void ClearHandles();
    int HitTestHandle(double x, double y);
    void HideDragOverlays();
    void EndDrag(bool commit);
    bool HandleSingleClickAt(double x, double y);
    HWND GetMainWindowHandle() const;

    std::atomic<ULONG> ref_count_{1};
    ComPtr<IDispatch> app_;
    ComPtr<IDispatch> attrs_;
    ComPtr<IDispatch> doc_;
    ComPtr<IDispatch> preview_curve_;
    ComPtr<IDispatch> preview_text_;
    ComPtr<IDispatch> marquee_curve_;
    std::vector<ActiveHandleEntry> handles_;
    OutlineParams last_params_;

    // Active drag state
    bool is_dragging_ = false;
    int drag_index_ = -1;
    double drag_start_x_ = 0.0;
    double drag_start_y_ = 0.0;
    double drag_current_offset_user_ = 0.0;
    ULONGLONG last_preview_tick_ = 0;
    ExtractedBoundary drag_cached_extracted_;
    bool drag_has_cached_extracted_ = false;

    // Marquee selection drag state
    bool is_marquee_ = false;
    bool marquee_pending_ = false;
    bool marquee_moved_ = false;
    bool suppress_next_click_ = false;
    double marquee_start_x_ = 0.0;
    double marquee_start_y_ = 0.0;
    double marquee_curr_x_ = 0.0;
    double marquee_curr_y_ = 0.0;
};

}  // namespace corel_outline
