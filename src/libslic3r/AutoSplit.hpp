#pragma once

#include <array>
#include <cstddef>
#include <vector>

#include "Point.hpp"
#include "TriangleMesh.hpp"

namespace Slic3r {

// [r]evo: cutting a model that does not fit the printer into parts that do.
// The planner picks as few axis-aligned cuts as each axis needs and moves each cut, within the room the bed leaves,
// to where it crosses the model best: no thin features cut through (they would be fragile and need connectors of
// their own) and few separate islands in the section (each one needs a connector).
struct AutoSplitParams
{
    Vec3d  limit{350., 350., 300.}; // largest part size per axis, bed minus margin
    double min_part   = 10.;        // no part thinner than this along a cut axis
    double thin_area  = 25.;        // a section island smaller than this (mm²) is a feature cut through
    int    candidates = 41;         // positions tried per cut
};

struct AutoSplitPlan
{
    std::array<std::vector<double>, 3> cuts; // cut positions per axis (world coordinates of the mesh)
    size_t parts() const { return (cuts[0].size() + 1) * (cuts[1].size() + 1) * (cuts[2].size() + 1); }
};

AutoSplitPlan auto_split_plan(const indexed_triangle_set &mesh, const AutoSplitParams &params = {});

// How the parts are joined across each cut face.
enum class SplitJoint { Glue, Magnet, Dowel };

struct AutoSplitJoints
{
    SplitJoint type      = SplitJoint::Glue;
    double     diameter  = 6.;  // magnet or dowel diameter
    double     depth     = 3.;  // magnet thickness, or how deep the dowel goes into each side
    double     clearance = 0.2; // added to the hole diameter and depth
    double     wall      = 2.;  // least material between a hole and the outside or another cut
    int        per_island = 2;  // joints per separate island of a cut face, if it has room
};

struct AutoSplitResult
{
    std::vector<indexed_triangle_set> parts;
    std::vector<indexed_triangle_set> dowels; // printed separately, one per dowel joint
    size_t                            joints = 0;
};

// The mesh cut along the plan; empty pieces (no model in that cell) are left out. Joints are holes on both sides of a
// cut face: one pair per island of the face where the hole and its wall fit, more on large islands.
AutoSplitResult auto_split(const indexed_triangle_set &mesh, const AutoSplitPlan &plan, const AutoSplitJoints &joints = {});

} // namespace Slic3r
