# CorelDRAW Shape Outline Plugin (`ShapeOutlinePlugin.cpg`)

A lightweight, dependency-free native C++ `.cpg` plugin for **CorelDRAW (`v16 / X6` through the latest 2024–2026 releases)** in both **64-bit (`x64`)** and **32-bit (`x86`)** builds.

---

## Features
- **Pick-Style Selection + Marquee Drag**:
  - **Single-object click**: Click any object (circle, rectangle, polygon, artistic/paragraph text, group, or irregular curve) to open the outline dialog for that object.
  - **Click-and-drag marquee box**: Drag across multiple objects to select them together, then choose **Multi-Object Mode**:
    - **Separate (Each Object)**: creates an individual outline object above each selected shape.
    - **Common Boundary (Merged)**: welds overlapping/touching shapes into one shared boundary while preserving enclosed/nested holes.
  - **Native zoom & undo**: Mouse-wheel zoom, `F2`/`F3`/`Z`, Shift+click, and `Ctrl+Z` / `Ctrl+Y` work while the tool is active.
- **Inner & Outer Boundary Detection**:
  - Separates outer perimeters from inner holes/cutouts using topological subpath containment.
  - Supports **Both (Outer + Inner)**, **Outer Boundary Only**, or **Inner Boundary Only (Holes)**, plus **Standard Solid (Outer +, Hole -)** vs **Expand Both Outward (+)**.
- **Customizable Units, Corners & Stroke**:
  - Default offset `0.5` (auto-adapts to your active document unit: `mm`, `cm`, `in`, `pt`, `px`, `ft`, `m`).
  - **Round**, **Miter**, or **Bevel** corners, custom stroke width (`pt`), and **black** default outline color (or inherits the source object's stroke color if it has one).
- **Interactive Resize Handle**:
  - Each generated outline shape is placed directly above the source object (`OrderFrontOf`) and displays a draggable **`IVGOnScreenHandle`** point when the tool is active.
  - Dragging shows a live dashed preview and distance readout, and commits in a single Undo step.
- **Zero External Dependencies**:
  - Compiled with `/MT` static CRT and late-bound COM `IDispatch` (no Visual Studio or runtime redistributables required on user machines).

---

## Quick Install (For End Users)
1. Download and extract the release `.zip` (e.g. `ShapeOutlinePlugin-v1.0.0.zip`) anywhere on your PC (e.g. `C:\Tools\ShapeOutlinePlugin`).
2. **Close CorelDRAW completely**.
3. Open **PowerShell as Administrator** and run:
   ```powershell
   powershell -ExecutionPolicy Bypass -File "C:\Tools\ShapeOutlinePlugin\scripts\install_plugin.ps1" -ForceCloseCorel
   ```
   *(Replace `C:\Tools\ShapeOutlinePlugin` with your extracted folder path.)*
4. Open **CorelDRAW** and open/create a document.

### How to Launch & Use
- Click the blue concentric-circle **Shape Outline** icon right next to **New** on the top **Standard** toolbar (also available under **Tools → Shape Outline** or **Window → Toolbars → Shape Outline**), **or** press **`Ctrl+Alt+C`**.
- **Click** a shape (or **drag a selection box** around multiple shapes), enter your offset distance & unit, and click **Create Outline**.
- Drag the blue **on-screen handle** on any generated outline shape to resize it interactively.

### Installer Options
- `-ForceCloseCorel`: closes running `CorelDRW.exe` instances before copying `.cpg` files and updating `_default.cdws`.
- `-WorkspaceOnly`: updates `%LOCALAPPDATA%\CorelOutlinePlugin\ShapeOutlineIcon.png` and user `_default.cdws` toolbar/shortcut entries without modifying `Program Files`.
- `-Uninstall`: removes installed `.cpg` files, `Addons\ShapeOutline`, and workspace UI/shortcut entries.

---

## Build from Source (Developers)
Requires Visual Studio C++ build tools (`build.bat` targets VS 2026 / `18\Community` `vcvars64.bat` & `vcvarsamd64_x86.bat`):

```cmd
build.bat
```

Outputs:
- `dist\x64\ShapeOutlinePlugin.cpg`
- `dist\x86\ShapeOutlinePlugin.cpg`

Run live CorelDRAW COM geometry & persistence verification:
```powershell
powershell -ExecutionPolicy Bypass -File tests\test_com_live.ps1
```
