#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <queue>
#include <unordered_map>
#include <vector>

namespace corel_outline {

struct ImagePoint {
    double x = 0.0;
    double y = 0.0;
};

struct ImagePolygon {
    std::vector<ImagePoint> points;  // Closed loop (first != last; implicit edge last -> first)
    double signed_area = 0.0;
};

namespace detail {

inline double PointToSegmentDistSq(
    const ImagePoint& p,
    const ImagePoint& a,
    const ImagePoint& b) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double len2 = dx * dx + dy * dy;
    if (len2 <= 1e-12) {
        const double ex = p.x - a.x;
        const double ey = p.y - a.y;
        return ex * ex + ey * ey;
    }
    double t = ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2;
    t = (std::max)(0.0, (std::min)(1.0, t));
    const double px = a.x + t * dx - p.x;
    const double py = a.y + t * dy - p.y;
    return px * px + py * py;
}

inline void DouglasPeuckerOpen(
    const std::vector<ImagePoint>& pts,
    size_t first,
    size_t last,
    double eps2,
    std::vector<uint8_t>* keep) {
    if (last <= first + 1) return;
    double max_d2 = -1.0;
    size_t idx = first;
    for (size_t i = first + 1; i < last; ++i) {
        const double d2 = PointToSegmentDistSq(pts[i], pts[first], pts[last]);
        if (d2 > max_d2) {
            max_d2 = d2;
            idx = i;
        }
    }
    if (max_d2 > eps2) {
        (*keep)[idx] = 1;
        DouglasPeuckerOpen(pts, first, idx, eps2, keep);
        DouglasPeuckerOpen(pts, idx, last, eps2, keep);
    }
}

inline std::vector<ImagePoint> SimplifyClosedPolygon(
    const std::vector<ImagePoint>& pts,
    double eps) {
    const size_t n = pts.size();
    if (n <= 4) return pts;

    // Find two maximally distant vertices to split closed loop into two open chains
    size_t i0 = 0;
    size_t i1 = n / 2;
    double best_d2 = -1.0;
    for (size_t i = 0; i < n; ++i) {
        const double dx = pts[i].x - pts[0].x;
        const double dy = pts[i].y - pts[0].y;
        const double d2 = dx * dx + dy * dy;
        if (d2 > best_d2) {
            best_d2 = d2;
            i1 = i;
        }
    }
    best_d2 = -1.0;
    for (size_t i = 0; i < n; ++i) {
        const double dx = pts[i].x - pts[i1].x;
        const double dy = pts[i].y - pts[i1].y;
        const double d2 = dx * dx + dy * dy;
        if (d2 > best_d2) {
            best_d2 = d2;
            i0 = i;
        }
    }
    if (i0 == i1) return pts;
    if (i0 > i1) std::swap(i0, i1);

    std::vector<ImagePoint> chain1;
    chain1.reserve(i1 - i0 + 1);
    for (size_t i = i0; i <= i1; ++i) chain1.push_back(pts[i]);

    std::vector<ImagePoint> chain2;
    chain2.reserve((n - i1) + i0 + 1);
    for (size_t i = i1; i < n; ++i) chain2.push_back(pts[i]);
    for (size_t i = 0; i <= i0; ++i) chain2.push_back(pts[i]);

    const double eps2 = eps * eps;
    std::vector<uint8_t> k1(chain1.size(), 0);
    k1.front() = 1;
    k1.back() = 1;
    DouglasPeuckerOpen(chain1, 0, chain1.size() - 1, eps2, &k1);

    std::vector<uint8_t> k2(chain2.size(), 0);
    k2.front() = 1;
    k2.back() = 1;
    DouglasPeuckerOpen(chain2, 0, chain2.size() - 1, eps2, &k2);

    std::vector<ImagePoint> out;
    for (size_t i = 0; i + 1 < chain1.size(); ++i) {
        if (k1[i]) out.push_back(chain1[i]);
    }
    for (size_t i = 0; i + 1 < chain2.size(); ++i) {
        if (k2[i]) out.push_back(chain2[i]);
    }
    return (out.size() >= 3) ? out : pts;
}

inline double ComputeSignedArea(const std::vector<ImagePoint>& pts) {
    double a = 0.0;
    const size_t n = pts.size();
    for (size_t i = 0; i < n; ++i) {
        const auto& p = pts[i];
        const auto& q = pts[(i + 1) % n];
        a += (p.x * q.y - q.x * p.y);
    }
    return 0.5 * a;
}

inline int ColorDistL1(const uint8_t* a, const uint8_t* b) {
    return std::abs(static_cast<int>(a[0]) - static_cast<int>(b[0])) +
           std::abs(static_cast<int>(a[1]) - static_cast<int>(b[1])) +
           std::abs(static_cast<int>(a[2]) - static_cast<int>(b[2]));
}

}  // namespace detail

/**
 * Extracts foreground outer and inner-hole boundary polygons from an image (`width x height` BGRA).
 * Supports:
 *  1) Alpha-transparent PNGs/bitmaps (alpha >= 32 is foreground).
 *  2) Opaque images with a uniform border/background color (corner flood-fill + interior hole check).
 *  3) Full-bleed photos (falls back to the image's outer rectangle).
 */
inline std::vector<ImagePolygon> ExtractImageBoundaryPolygons(
    const uint8_t* bgra,
    int width,
    int height,
    double simplify_eps_px = 1.25) {
    std::vector<ImagePolygon> result;
    if (!bgra || width <= 1 || height <= 1) return result;

    const int pw = width + 2;
    const int ph = height + 2;
    std::vector<uint8_t> mask(static_cast<size_t>(pw) * static_cast<size_t>(ph), 0);
    auto at_mask = [&](int x, int y) -> uint8_t& {
        return mask[static_cast<size_t>(y + 1) * static_cast<size_t>(pw) + static_cast<size_t>(x + 1)];
    };

    // 1. Detect whether the image uses meaningful alpha transparency
    bool has_transparent = false;
    bool has_opaque = false;
    for (int y = 0; y < height; ++y) {
        const uint8_t* row = bgra + static_cast<size_t>(y) * static_cast<size_t>(width) * 4;
        for (int x = 0; x < width; ++x) {
            const uint8_t a = row[x * 4 + 3];
            if (a <= 16) has_transparent = true;
            if (a >= 32) has_opaque = true;
        }
    }

    if (has_transparent && has_opaque) {
        for (int y = 0; y < height; ++y) {
            const uint8_t* row = bgra + static_cast<size_t>(y) * static_cast<size_t>(width) * 4;
            for (int x = 0; x < width; ++x) {
                at_mask(x, y) = (row[x * 4 + 3] >= 32) ? 1 : 0;
            }
        }
    } else {
        // 2. Opaque image: check if corners share a uniform background color
        const uint8_t* c0 = bgra;
        const uint8_t* c1 = bgra + static_cast<size_t>(width - 1) * 4;
        const uint8_t* c2 = bgra + static_cast<size_t>(height - 1) * static_cast<size_t>(width) * 4;
        const uint8_t* c3 = bgra + (static_cast<size_t>(height - 1) * static_cast<size_t>(width) + static_cast<size_t>(width - 1)) * 4;
        const uint8_t* corners[4] = {c0, c1, c2, c3};

        int best_agree = 0;
        const uint8_t* bg = c0;
        for (int i = 0; i < 4; ++i) {
            int agree = 0;
            for (int j = 0; j < 4; ++j) {
                if (detail::ColorDistL1(corners[i], corners[j]) <= 45) ++agree;
            }
            if (agree > best_agree) {
                best_agree = agree;
                bg = corners[i];
            }
        }

        if (best_agree < 3) {
            // Full-bleed photo with no uniform background: return exact bounding rectangle
            ImagePolygon rect;
            rect.points = {
                {0.0, 0.0},
                {static_cast<double>(width), 0.0},
                {static_cast<double>(width), static_cast<double>(height)},
                {0.0, static_cast<double>(height)},
            };
            rect.signed_area = static_cast<double>(width) * static_cast<double>(height);
            result.push_back(std::move(rect));
            return result;
        }

        // Start with all image pixels foreground (1), then flood-fill exterior background from edges
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                at_mask(x, y) = 1;
            }
        }

        const int kTol = 42;
        std::queue<std::pair<int, int>> q;
        auto try_seed = [&](int x, int y) {
            if (at_mask(x, y) == 0) return;
            const uint8_t* px = bgra + (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
            if (detail::ColorDistL1(px, bg) <= kTol) {
                at_mask(x, y) = 0;
                q.emplace(x, y);
            }
        };

        for (int x = 0; x < width; ++x) {
            try_seed(x, 0);
            try_seed(x, height - 1);
        }
        for (int y = 1; y < height - 1; ++y) {
            try_seed(0, y);
            try_seed(width - 1, y);
        }

        const int dx4[4] = {1, -1, 0, 0};
        const int dy4[4] = {0, 0, 1, -1};
        while (!q.empty()) {
            auto [cx, cy] = q.front();
            q.pop();
            for (int k = 0; k < 4; ++k) {
                const int nx = cx + dx4[k];
                const int ny = cy + dy4[k];
                if (nx < 0 || nx >= width || ny < 0 || ny >= height) continue;
                if (at_mask(nx, ny) == 0) continue;
                const uint8_t* px = bgra + (static_cast<size_t>(ny) * static_cast<size_t>(width) + static_cast<size_t>(nx)) * 4;
                if (detail::ColorDistL1(px, bg) <= kTol) {
                    at_mask(nx, ny) = 0;
                    q.emplace(nx, ny);
                }
            }
        }

        // Also detect enclosed interior background-colored holes (size >= 64 px)
        std::vector<uint8_t> visited(static_cast<size_t>(width) * static_cast<size_t>(height), 0);
        const size_t min_hole_px = (std::max)(static_cast<size_t>(48), static_cast<size_t>(width) * static_cast<size_t>(height) / 400);
        for (int y = 1; y < height - 1; ++y) {
            for (int x = 1; x < width - 1; ++x) {
                const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x);
                if (at_mask(x, y) == 0 || visited[idx]) continue;
                const uint8_t* px0 = bgra + idx * 4;
                if (detail::ColorDistL1(px0, bg) > kTol) continue;

                std::vector<std::pair<int, int>> comp;
                std::queue<std::pair<int, int>> hq;
                visited[idx] = 1;
                hq.emplace(x, y);
                while (!hq.empty()) {
                    auto [cx, cy] = hq.front();
                    hq.pop();
                    comp.emplace_back(cx, cy);
                    for (int k = 0; k < 4; ++k) {
                        const int nx = cx + dx4[k];
                        const int ny = cy + dy4[k];
                        if (nx < 0 || nx >= width || ny < 0 || ny >= height) continue;
                        const size_t nidx = static_cast<size_t>(ny) * static_cast<size_t>(width) + static_cast<size_t>(nx);
                        if (visited[nidx] || at_mask(nx, ny) == 0) continue;
                        const uint8_t* npx = bgra + nidx * 4;
                        if (detail::ColorDistL1(npx, bg) <= kTol) {
                            visited[nidx] = 1;
                            hq.emplace(nx, ny);
                        }
                    }
                }
                if (comp.size() >= min_hole_px) {
                    for (const auto& pt : comp) {
                        at_mask(pt.first, pt.second) = 0;
                    }
                }
            }
        }
    }

    // 3. Build directed boundary half-edges on vertex grid (0..width, 0..height)
    // Keeping foreground pixel on the LEFT of every directed edge:
    //  - Horizontal top edge of fg pixel (x,y): (x+1,y) -> (x,y) when mask(x,y)==1 and mask(x,y-1)==0
    //  - Horizontal bottom edge of fg pixel (x,y): (x,y+1) -> (x+1,y+1) when mask(x,y)==1 and mask(x,y+1)==0
    //  - Vertical left edge of fg pixel (x,y): (x,y) -> (x,y+1) when mask(x,y)==1 and mask(x-1,y)==0
    //  - Vertical right edge of fg pixel (x,y): (x+1,y+1) -> (x+1,y) when mask(x,y)==1 and mask(x+1,y)==0
    struct Edge {
        int x1, y1, x2, y2;
        bool used = false;
    };
    std::vector<Edge> edges;
    auto pack_v = [&](int vx, int vy) -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(vx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(vy));
    };
    std::unordered_map<uint64_t, std::vector<size_t>> adj;

    auto add_edge = [&](int x1, int y1, int x2, int y2) {
        const size_t eid = edges.size();
        edges.push_back({x1, y1, x2, y2, false});
        adj[pack_v(x1, y1)].push_back(eid);
    };

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (at_mask(x, y) == 0) continue;
            if (at_mask(x, y - 1) == 0) add_edge(x + 1, y, x, y);
            if (at_mask(x, y + 1) == 0) add_edge(x, y + 1, x + 1, y + 1);
            if (at_mask(x - 1, y) == 0) add_edge(x, y, x, y + 1);
            if (at_mask(x + 1, y) == 0) add_edge(x + 1, y + 1, x + 1, y);
        }
    }

    const double min_area = 16.0;
    for (size_t i = 0; i < edges.size(); ++i) {
        if (edges[i].used) continue;
        std::vector<ImagePoint> poly;
        size_t cur = i;
        while (!edges[cur].used) {
            edges[cur].used = true;
            const auto& e = edges[cur];
            // Collapse collinear runs before appending
            if (poly.size() >= 2) {
                const auto& a = poly[poly.size() - 2];
                const auto& b = poly[poly.size() - 1];
                const double dx1 = b.x - a.x, dy1 = b.y - a.y;
                const double dx2 = e.x1 - b.x, dy2 = e.y1 - b.y;
                if (std::fabs(dx1 * dy2 - dy1 * dx2) < 1e-9) {
                    poly.back() = {static_cast<double>(e.x1), static_cast<double>(e.y1)};
                } else {
                    poly.push_back({static_cast<double>(e.x1), static_cast<double>(e.y1)});
                }
            } else {
                poly.push_back({static_cast<double>(e.x1), static_cast<double>(e.y1)});
            }

            const uint64_t next_key = pack_v(e.x2, e.y2);
            auto it = adj.find(next_key);
            if (it == adj.end()) break;

            // Choose unused outgoing edge; prefer turning left (keeps outer/hole loops cleanly separated at saddle corners)
            const int in_dx = e.x2 - e.x1;
            const int in_dy = e.y2 - e.y1;
            size_t next_eid = SIZE_MAX;
            int best_score = -99;
            for (size_t cand : it->second) {
                if (edges[cand].used) continue;
                const int out_dx = edges[cand].x2 - edges[cand].x1;
                const int out_dy = edges[cand].y2 - edges[cand].y1;
                const int cross = in_dx * out_dy - in_dy * out_dx;
                const int dot = in_dx * out_dx + in_dy * out_dy;
                // Left turn (cross < 0 in Y-down) > straight (cross == 0, dot > 0) > right turn (cross > 0)
                int score = (cross < 0) ? 3 : ((cross == 0 && dot > 0) ? 2 : 1);
                if (score > best_score) {
                    best_score = score;
                    next_eid = cand;
                }
            }
            if (next_eid == SIZE_MAX) break;
            cur = next_eid;
        }

        if (poly.size() >= 3) {
            auto simplified = detail::SimplifyClosedPolygon(poly, simplify_eps_px);
            const double area = detail::ComputeSignedArea(simplified);
            if (std::fabs(area) >= min_area) {
                ImagePolygon ip;
                ip.points = std::move(simplified);
                ip.signed_area = area;
                result.push_back(std::move(ip));
            }
        }
    }

    return result;
}

}  // namespace corel_outline
