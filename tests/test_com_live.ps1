$ErrorActionPreference = "Stop"

Write-Host "=== CorelDRAW Live COM Geometry & API Smoke Test ==="
$app = New-Object -ComObject "CorelDRAW.Application"
$app.Visible = $false
$wasOptimization = $app.Optimization
$app.Optimization = $true

try {
    Write-Host "Connected to CorelDRAW Version: $($app.Version) (Major=$($app.VersionMajor))"
    $doc = $app.CreateDocument()
    $doc.Unit = 3 # cdrMillimeter
    $layer = $doc.ActiveLayer

    # Test 1: Circle of radius 5 mm + offset 3 mm => radius 8 mm (diameter 16 mm)
    $circle = $layer.CreateEllipse2(50, 50, 5)
    $crv = $circle.DisplayCurve
    $outCrv = $crv.Contour(3.0, 1, 1, 2, 15.0) # cdrContourOutside, RoundCap, RoundCorner
    $outShape = $layer.CreateCurve($outCrv)
    $outShape.Fill.ApplyNoFill()
    $outShape.OrderFrontOf($circle)

    $w = $outShape.SizeWidth
    $h = $outShape.SizeHeight
    Write-Host ("Circle R=5 + 3 => Outline size: {0:F4} x {1:F4} mm (expected ~16.0 x 16.0)" -f $w, $h)
    if ([Math]::Abs($w - 16.0) -gt 0.05 -or [Math]::Abs($h - 16.0) -gt 0.05) {
        throw "Circle outline size mismatch: $w x $h"
    }
    if (-not $outShape.OrderIsInFrontOf($circle)) {
        throw "Outline shape was not placed above source shape!"
    }

    # Test 2: Compound Ring (Outer R=20, Inner Hole R=10) -> inner + outer boundary detection
    $outerRing = $layer.CreateEllipse2(120, 50, 20)
    $innerHole = $layer.CreateEllipse2(120, 50, 10)
    $ringRange = $app.CreateShapeRange()
    $ringRange.Add($outerRing)
    $ringRange.Add($innerHole)
    $ring = $ringRange.Combine()
    $ringCurve = $ring.DisplayCurve
    $spCount = $ringCurve.SubPaths.Count
    Write-Host "Compound Ring SubPaths: $spCount"
    if ($spCount -ne 2) { throw "Expected 2 subpaths on ring, got $spCount" }

    $sp1 = $ringCurve.SubPaths.Item(1)
    $sp2 = $ringCurve.SubPaths.Item(2)
    $a1 = [Math]::Abs($sp1.Area)
    $a2 = [Math]::Abs($sp2.Area)
    $px = 0.0; $py = 0.0
    if ($a1 -gt $a2) {
        $sp2.GetPointPositionAt([ref]$px, [ref]$py, 0.5, 1)
        $inside = $sp1.IsPointInside($px, $py)
    } else {
        $sp1.GetPointPositionAt([ref]$px, [ref]$py, 0.5, 1)
        $inside = $sp2.IsPointInside($px, $py)
    }
    Write-Host "Inner hole containment detected: $inside"
    if (-not $inside) { throw "Failed to detect inner boundary inside outer boundary!" }

    # Test 3: Properties metadata & SetCurve persistence
    $outShape.Properties.Item("ShapeOutlinePlugin_Meta_v1", 1) = "1|0|3|3|0|0|0|0.5|58|50|1|0|50|50|50|50"
    $outShape.Properties.SetCurve("ShapeOutlinePlugin_BaseCurve_v1", $crv)
    $readMeta = $outShape.Properties.Item("ShapeOutlinePlugin_Meta_v1", 1)
    $readCrv = $outShape.Properties.GetCurve("ShapeOutlinePlugin_BaseCurve_v1")
    if (-not $readMeta -or $readCrv.SubPaths.Count -lt 1) {
        throw "Shape.Properties persistence check failed!"
    }
    Write-Host "[PASS] Shape.Properties metadata + BaseCurve persistence verified"

    $doc.Close()
    Write-Host "=== ALL LIVE CORELDRAW COM CHECKS PASSED ==="
} finally {
    $app.Optimization = $wasOptimization
}
