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
// moving runs of one to three groups to a better place (Or-opt), which never reverses a group. A group with a free
// seam is entered at its point nearest to the nozzle; the Or-opt pass keeps the entries the greedy chain chose.
namespace WallOrder {

struct Unit
{
    Point entry;
    Point exit;
    // A hole whose seam is free: the nozzle enters it at the ring point nearest to where it is and, after all the
    // concentric walls, leaves it near that point. Empty for a unit with a fixed seam.
    Points ring;
    // A path that may be printed either way round: entered at whichever end is nearer.
    bool reversible{false};
};

// What a travel between two points costs, in millimetres of travel. Longer travels also retract and lift the
// nozzle, which takes about as long as some millimetres of travel each.
struct Cost
{
    double retract_min{0.};     // travels longer than this retract (scaled)
    double retract_penalty{0.}; // scaled travel worth one retraction
    double lift_min{1e30};      // travels longer than this lift the nozzle (scaled)
    double lift_penalty{0.};    // scaled travel worth one lift
    double operator()(const Point &a, const Point &b) const;
};

// Where the nozzle enters `unit` coming from `from`, and where it leaves the unit entered at `entry`.
Point entry_from(const Unit &unit, const Point &from);
Point exit_from(const Unit &unit, const Point &entry);

// Splits walls listed in generation order into groups of concentric walls: two walls share a group when one
// bounding box holds the other and no side of the two is further apart than `max_gap`. Inside a group the walls
// keep their generation order.
std::vector<std::vector<size_t>> group_concentric(const std::vector<BoundingBox> &boxes, coord_t max_gap);

// Travel from `start` through the units in `order`.
double travel_length(const std::vector<Unit> &units, const std::vector<size_t> &order, const Point &start,
                     const Cost &cost = {});

// The order of the units with the shortest travel found, starting from `start`.
// `entries`, when given, receives the point each unit of the order is entered at.
std::vector<size_t> order_units(const std::vector<Unit> &units, const Point &start, const Cost &cost = {},
                                std::vector<Point> *entries = nullptr);

} // namespace WallOrder
} // namespace Slic3r
