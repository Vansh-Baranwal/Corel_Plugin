#include <cassert>
#include <cmath>
#include <iostream>
#include <vector>

#include "../src/geometry_logic.hpp"
#include "../src/image_tracer.hpp"

using namespace corel_outline;

namespace {

bool ApproxEqual(double a, double b, double tol = 1e-6) {
    return std::fabs(a - b) <= tol;
}

void TestUnitConversions() {
    // 25.4 mm == 1 inch
    assert(ApproxEqual(ConvertUnitExact(25.4, 3, 1), 1.0));
    // 2.54 cm == 1 inch
    assert(ApproxEqual(ConvertUnitExact(2.54, 4, 1), 1.0));
    // 72 pt == 1 inch
    assert(ApproxEqual(ConvertUnitExact(72.0, 14, 1), 1.0));
    // 3 mm -> cm == 0.3 cm
    assert(ApproxEqual(ConvertUnitExact(3.0, 3, 4), 0.3));
    // Circle radius 5 + offset 3 -> radius 8
    const double src_radius = 5.0;
    const double offset = 3.0;
    assert(ApproxEqual(src_radius + offset, 8.0));
    std::cout << "[PASS] TestUnitConversions\n";
}

void TestInnerOuterClassification() {
    // Case 1: Single outer shape (no holes)
    {
        std::vector<SubpathBounds> sps = {{true, 0, 0, 10, 10, 100}};
        auto roles = ClassifySubpathNesting(sps, [](size_t, size_t) { return false; });
        assert(roles.size() == 1 && roles[0] == BoundaryRole::Outer);
    }

    // Case 2: Ring / Donut (outer 0..20, inner hole 5..15)
    {
        std::vector<SubpathBounds> sps = {
            {true, 0, 0, 20, 20, 314.15},
            {true, 5, 5, 15, 15, 78.53},
        };
        auto roles = ClassifySubpathNesting(sps, [](size_t o, size_t i) {
            return o == 0 && i == 1;
        });
        assert(roles[0] == BoundaryRole::Outer);
        assert(roles[1] == BoundaryRole::Inner);
    }

    // Case 3: Irregular shape with 2 holes AND a nested island inside hole 1
    // (0: main outer, 1: hole A, 2: island inside hole A, 3: hole B)
    {
        std::vector<SubpathBounds> sps = {
            {true, 0, 0, 100, 100, 10000},
            {true, 10, 10, 50, 50, 1600},
            {true, 20, 20, 30, 30, 100},
            {true, 60, 60, 90, 90, 900},
        };
        auto roles = ClassifySubpathNesting(sps, [](size_t o, size_t i) {
            if (o == 0 && (i == 1 || i == 2 || i == 3)) return true;
            if (o == 1 && i == 2) return true;
            return false;
        });
        assert(roles[0] == BoundaryRole::Outer);
        assert(roles[1] == BoundaryRole::Inner);
        assert(roles[2] == BoundaryRole::Outer);  // island at depth 2 is an outer boundary
        assert(roles[3] == BoundaryRole::Inner);
    }

    // Case 4: Open subpath stays Outer
    {
        std::vector<SubpathBounds> sps = {{false, 0, 0, 10, 10, 0}};
        auto roles = ClassifySubpathNesting(sps, [](size_t, size_t) { return false; });
        assert(roles[0] == BoundaryRole::Outer);
    }
    std::cout << "[PASS] TestInnerOuterClassification\n";
}

void TestMetadataRoundTrip() {
    OutlineMetadata m;
    m.source_static_id = 42;
    m.distance = 3.25;
    m.unit = 3;  // mm
    m.boundary_mode = BoundaryMode::Both;
    m.inner_direction = InnerDirection::StandardSolid;
    m.corner_choice = CornerChoice::Miter;
    m.outline_width_pt = 0.75;
    m.anchor_x = 12.5;
    m.anchor_y = -4.25;
    m.normal_x = 0.6;
    m.normal_y = 0.8;
    m.base_center_x = 10.0;
    m.base_center_y = 20.0;
    m.current_center_x = 11.0;
    m.current_center_y = 22.0;

    const std::wstring encoded = SerializeMetadata(m);
    OutlineMetadata decoded;
    assert(DeserializeMetadata(encoded, &decoded));
    assert(decoded.source_static_id == 42);
    assert(ApproxEqual(decoded.distance, 3.25));
    assert(decoded.unit == 3);
    assert(decoded.boundary_mode == BoundaryMode::Both);
    assert(decoded.inner_direction == InnerDirection::StandardSolid);
    assert(decoded.corner_choice == CornerChoice::Miter);
    assert(ApproxEqual(decoded.outline_width_pt, 0.75));
    assert(ApproxEqual(decoded.anchor_x, 12.5));
    assert(ApproxEqual(decoded.anchor_y, -4.25));
    assert(ApproxEqual(decoded.normal_x, 0.6));
    assert(ApproxEqual(decoded.normal_y, 0.8));
    assert(ApproxEqual(decoded.base_center_x, 10.0));
    assert(ApproxEqual(decoded.current_center_y, 22.0));

    OutlineMetadata invalid;
    assert(!DeserializeMetadata(L"corrupt|data", &invalid));
    std::cout << "[PASS] TestMetadataRoundTrip\n";
}

void TestDragProjectionAndFormatting() {
    // Normal (1, 0), move right by 2.5 -> +2.5
    assert(ApproxEqual(ComputeSignedNormalProjection(10, 5, 12.5, 99, 1, 0), 2.5));
    // Diagonal normal (3, 4) -> normalized (0.6, 0.8), move (3, 4) -> 5.0
    assert(ApproxEqual(ComputeSignedNormalProjection(0, 0, 3, 4, 3, 4), 5.0));
    // Opposite move -> negative
    assert(ApproxEqual(ComputeSignedNormalProjection(0, 0, -3, -4, 3, 4), -5.0));

    const std::wstring pos = FormatDragDistanceText(1.5, 4.5, L"mm");
    assert(pos == L"Move: +1.50 mm  |  Offset: 4.50 mm");
    const std::wstring neg = FormatDragDistanceText(-0.75, 2.25, L"mm");
    assert(neg == L"Move: -0.75 mm  |  Offset: 2.25 mm");
    std::cout << "[PASS] TestDragProjectionAndFormatting\n";
}

void TestCurveSerializationRoundTrip() {
    SerializedSubpath outer;
    outer.closed = true;
    outer.start_x = 0.0;
    outer.start_y = 0.0;
    outer.segments.push_back({0, 10.0, 0.0, 0, 0, 0, 0});
    outer.segments.push_back({1, 10.0, 10.0, 12.0, 3.0, 12.0, 7.0});
    outer.segments.push_back({0, 0.0, 0.0, 0, 0, 0, 0});

    SerializedSubpath hole;
    hole.closed = true;
    hole.start_x = 3.0;
    hole.start_y = 3.0;
    hole.segments.push_back({0, 7.0, 3.0, 0, 0, 0, 0});

    std::vector<SerializedSubpath> input = {outer, hole};
    const std::wstring encoded = SerializeCurveData(input);
    std::vector<SerializedSubpath> decoded;
    assert(DeserializeCurveData(encoded, &decoded));
    assert(decoded.size() == 2);
    assert(decoded[0].closed && decoded[0].segments.size() == 3);
    assert(decoded[0].segments[1].type == 1);
    assert(ApproxEqual(decoded[0].segments[1].c1x, 12.0));
    assert(ApproxEqual(decoded[0].segments[1].c2y, 7.0));
    assert(decoded[1].closed && ApproxEqual(decoded[1].start_x, 3.0));
    assert(!DeserializeCurveData(L"bad", &decoded));
    std::cout << "[PASS] TestCurveSerializationRoundTrip\n";
}

void TestImageBoundaryExtraction() {
    // 1. Alpha-transparent 64x64 ring (outer r=24, inner hole r=10)
    const int W = 64, H = 64;
    std::vector<uint8_t> alpha_ring(static_cast<size_t>(W) * H * 4, 0);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const double d = std::hypot(x - 32.0, y - 32.0);
            if (d <= 24.0 && d >= 10.0) {
                const size_t idx = (static_cast<size_t>(y) * W + x) * 4;
                alpha_ring[idx + 2] = 220;
                alpha_ring[idx + 3] = 255;
            }
        }
    }
    auto polys_alpha = ExtractImageBoundaryPolygons(alpha_ring.data(), W, H, 1.0);
    assert(polys_alpha.size() == 2);

    // 2. Opaque white-background 64x64 square with an interior white hole
    std::vector<uint8_t> opaque_hole(static_cast<size_t>(W) * H * 4, 255);
    for (int y = 10; y < 54; ++y) {
        for (int x = 10; x < 54; ++x) {
            if (x >= 24 && x < 40 && y >= 24 && y < 40) continue;  // interior white hole (16x16 = 256 px)
            const size_t idx = (static_cast<size_t>(y) * W + x) * 4;
            opaque_hole[idx + 0] = 20;
            opaque_hole[idx + 1] = 40;
            opaque_hole[idx + 2] = 200;
            opaque_hole[idx + 3] = 255;
        }
    }
    auto polys_opaque = ExtractImageBoundaryPolygons(opaque_hole.data(), W, H, 1.0);
    assert(polys_opaque.size() == 2);

    // 3. Full-bleed gradient photo (different corner colors) -> 1 bounding rect
    std::vector<uint8_t> photo(static_cast<size_t>(W) * H * 4, 255);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const size_t idx = (static_cast<size_t>(y) * W + x) * 4;
            photo[idx + 0] = static_cast<uint8_t>(x * 4);
            photo[idx + 1] = static_cast<uint8_t>(y * 4);
            photo[idx + 2] = static_cast<uint8_t>((x + y) * 2);
            photo[idx + 3] = 255;
        }
    }
    auto polys_photo = ExtractImageBoundaryPolygons(photo.data(), W, H, 1.0);
    assert(polys_photo.size() == 1);
    std::cout << "[PASS] TestImageBoundaryExtraction\n";
}

}  // namespace

int main() {
    TestUnitConversions();
    TestInnerOuterClassification();
    TestMetadataRoundTrip();
    TestDragProjectionAndFormatting();
    TestCurveSerializationRoundTrip();
    TestImageBoundaryExtraction();
    std::cout << "All geometry & metadata unit tests passed.\n";
    return 0;
}
