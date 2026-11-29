# CorelDRAW Shape Outline Plugin (`ShapeOutlinePlugin.cpg`)

Lightweight, dependency-free native C++ `.cpg` plugin for **CorelDRAW versions > 15 (X6 / v16 through the latest 2024–2026 releases)** in both **64-bit (`x64`)** and **32-bit (`x86`)** builds.

## Features
- **Click-to-Outline Workflow**: Click **Shape Outline** on the Standard toolbar (or Plugin Commands), click any source object (circle, polygon, text, group, or irregular curve), enter the desired offset distance and unit (`mm`, `cm`, `in`, `pt`, `px`, `ft`, `m`), and generate a separate outline-only vector object directly above the source shape (`OrderFrontOf`).
- **Inner & Outer Boundary Detection**: Uses topological subpath containment (`SubPath.IsPointInside` + bounding box + area) to separate outer perimeters from inner holes/cutouts, supporting **Both (Outer + Inner)**, **Outer Only**, or **Inner Only**, plus **Standard Solid** vs **Expand Both Outward** directions.
- **Interactive Adjustment Handle + Live Distance Readout**: Each generated outline object receives persistent metadata (`Shape.Properties`) and displays an interactive **`IVGOnScreenHandle`** point when the Shape Outline tool is active. Dragging the handle shows a dashed live preview (`IVGOnScreenCurve`) and live movement/offset readout (`IVGOnScreenText`, e.g. `Move: +1.50 mm | Offset: 4.50 mm`), committing in a single Undo step.
- **Cross-Version Compatibility (`v16`–`v26+`)**:
  - Zero external runtime dependencies (`/MT` static CRT, pure Windows + COM `IDispatch` late binding).
  - Automatic fallback to `Shape.CreateContour` and `Document.GetUserClick` on CorelDRAW `v16` (`X6`) where `Curve.Contour` or `IVGToolState` may be absent.

## Build & Test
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

## Installation (Administrator PowerShell)
Close CorelDRAW completely, then run:
```powershell
powershell -ExecutionPolicy Bypass -File scripts\install_plugin.ps1
```
Optional switches:
- `-ForceCloseCorel`: closes running `CorelDRW.exe` instances before copying binaries.
- `-WorkspaceOnly`: updates `%LOCALAPPDATA%\CorelOutlinePlugin\ShapeOutlineIcon.png` and user `_default.cdws` toolbar entries without touching `Program Files`.
- `-Uninstall`: removes installed `.cpg`, `Addons\ShapeOutline`, and workspace entries.

This installs `ShapeOutlinePlugin.cpg` into `Draw\Plugins64` / `Draw\Plugins`, deploys `Addons\ShapeOutline\UserDraw.xslt` on CorelDRAW X7+, and registers the **Shape Outline** button on the **Standard** toolbar (next to **New**) and **Window → Toolbars → Shape Outline**.
