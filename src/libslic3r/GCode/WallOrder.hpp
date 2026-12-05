#pragma once

#include <cstddef>
#include <vector>

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/Point.hpp"

namespace Slic3r {

// Orders the walls of one island so the nozzle travels as little as possible between them.
//
// The perimeter generator orders walls before the seams are known, so on a part with many holes the nozzle
// jumps across the whole part between neighbouring holes. At G-code export the seam of every wall is known,
// which is where the nozzle really enters it.
//
// Walls around the same hole or contour form a group whose inner/outer order must stay as generated, so the
// unit of reordering is a group: the nozzle enters it at the seam of its first wall and leaves it at the end
// of its last one. The groups are chained greedily from the nozzle position and the chain is then improved by
// moving runs of one to three groups to a better place (Or-opt), which never reverses a group.
namespace WallOrder {

struct Unit
{
    Point entry;
    Point exit;
};

// Splits walls listed in generation order into groups of concentric walls: two walls share a group when one
// bounding box holds the other and no side of the two is further apart than `max_gap`. Inside a group the walls
// keep their generation order.
std::vector<std::vector<size_t>> group_concentric(const std::vector<BoundingBox> &boxes, coord_t max_gap);

// Travel from `start` through the units in `order`.
double travel_length(const std::vector<Unit> &units, const std::vector<size_t> &order, const Point &start);

// The order of the units with the shortest travel found, starting from `start`.
std::vector<size_t> order_units(const std::vector<Unit> &units, const Point &start);

} // namespace WallOrder
} // namespace Slic3r
