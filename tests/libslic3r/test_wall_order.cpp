#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <random>
#include <vector>

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/GCode/WallOrder.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/libslic3r.h"

using namespace Slic3r;

TEST_CASE("Walls far apart in generation order are chained by distance", "[WallOrder]")
{
    // 200 single walls scattered over a 200 mm square; generation order is random.
    std::mt19937                       rng(7);
    std::uniform_int_distribution<int> coord(0, 200);
    std::vector<WallOrder::Unit>       units;
    for (int i = 0; i < 200; ++i) {
        const Point p = Point::new_scale(coord(rng), coord(rng));
        units.push_back({p, p});
    }
    std::vector<size_t> generated(units.size());
    std::iota(generated.begin(), generated.end(), size_t(0));

    const std::vector<size_t> order = WallOrder::order_units(units, Point(0, 0));

    std::vector<size_t> sorted = order;
    std::sort(sorted.begin(), sorted.end());
    CHECK(sorted == generated); // every wall exactly once
    CHECK(WallOrder::travel_length(units, order, Point(0, 0)) < 0.25 * WallOrder::travel_length(units, generated, Point(0, 0)));
}

TEST_CASE("Walls around the same hole stay together in generation order", "[WallOrder]")
{
    // Inner and outer wall of hole A, a far hole B, then a third wall of hole A.
    const std::vector<BoundingBox> boxes{
        BoundingBox(Point::new_scale(0, 0), Point::new_scale(10, 10)),
        BoundingBox(Point::new_scale(100, 100), Point::new_scale(110, 110)),
        BoundingBox(Point::new_scale(0.5, 0.5), Point::new_scale(9.5, 9.5)),
    };
    const auto groups = WallOrder::group_concentric(boxes, scale_(2.5));
    REQUIRE(groups.size() == 2);
    CHECK(groups[0] == std::vector<size_t>{0, 2});
    CHECK(groups[1] == std::vector<size_t>{1});
}

TEST_CASE("A hole inside a much larger contour is a group of its own", "[WallOrder]")
{
    const std::vector<BoundingBox> boxes{
        BoundingBox(Point::new_scale(0, 0), Point::new_scale(100, 100)),
        BoundingBox(Point::new_scale(40, 40), Point::new_scale(50, 50)),
    };
    CHECK(WallOrder::group_concentric(boxes, scale_(2.5)).size() == 2);
}

TEST_CASE("Holes with free seams are entered at the point nearest to the nozzle", "[WallOrder]")
{
    // A row of round holes, 14 mm apart, all with their fixed seam on the far side from the start.
    std::vector<WallOrder::Unit> fixed, free;
    for (int i = 0; i < 8; ++i) {
        Points ring;
        for (int k = 0; k < 24; ++k) {
            const double a = k * PI / 12.;
            ring.push_back(Point::new_scale(14. * i + 6. * std::cos(a), 6. * std::sin(a)));
        }
        const Point seam = Point::new_scale(14. * i, 6.);
        fixed.push_back({seam, seam, {}});
        free.push_back({seam, seam, ring});
    }
    const Point start = Point::new_scale(-10., 0.);
    CHECK(WallOrder::entry_from(free[0], start) == Point::new_scale(-6., 0.));
    const double fixed_len = WallOrder::travel_length(fixed, WallOrder::order_units(fixed, start), start);
    const double free_len  = WallOrder::travel_length(free, WallOrder::order_units(free, start), start);
    CHECK(free_len < fixed_len);
}

TEST_CASE("A reversible path is entered at its nearer end", "[WallOrder]")
{
    WallOrder::Unit u{Point::new_scale(10., 0.), Point::new_scale(0., 0.), {}};
    u.reversible = true;
    const Point from = Point::new_scale(-1., 0.);
    CHECK(WallOrder::entry_from(u, from) == Point::new_scale(0., 0.));
    CHECK(WallOrder::exit_from(u, WallOrder::entry_from(u, from)) == Point::new_scale(10., 0.));
}

TEST_CASE("Travels that retract or lift cost more than their length", "[WallOrder]")
{
    WallOrder::Cost cost;
    cost.retract_min     = scale_(1.);
    cost.retract_penalty = scale_(5.);
    const Point a = Point::new_scale(0., 0.);
    CHECK(cost(a, Point::new_scale(0.5, 0.)) == Catch::Approx(scale_(0.5)));
    CHECK(cost(a, Point::new_scale(2., 0.)) == Catch::Approx(scale_(7.)));
}
