#!/usr/bin/env python3
"""Sample models of the [r]evo example presets: one simple, parametric part per preset, written as binary STL to
resources/revo_models/<preset id>.stl. The book's "Load the example" button puts the model on the plate together
with its preset.

    pip install trimesh manifold3d shapely numpy
    python3 scripts/book/models.py
"""

import math
import os

import numpy as np
import trimesh
from shapely.geometry import Polygon, Point
from shapely.ops import unary_union

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "resources", "revo_models")


def revolve(profile, sections=96):
    """Solid of revolution of a closed (r, z) profile around Z."""
    return trimesh.creation.revolve(np.array(profile, dtype=float), sections=sections)


def extrude(poly, h):
    return trimesh.creation.extrude_polygon(poly, h)


def box(x, y, z, at=(0, 0, 0)):
    m = trimesh.creation.box((x, y, z))
    m.apply_translation((at[0], at[1], at[2] + z / 2))
    return m


def cyl(r, h, at=(0, 0, 0), sections=64):
    m = trimesh.creation.cylinder(radius=r, height=h, sections=sections)
    m.apply_translation((at[0], at[1], at[2] + h / 2))
    return m


def diff(a, *b):
    return a.difference(trimesh.util.concatenate(b) if len(b) > 1 else b[0], engine="manifold")


def union(*m):
    return trimesh.boolean.union(m, engine="manifold")


def shell_profile(outer, wall):
    """Closed (r, z) profile of a thin wall following the outer curve, open at the top, with a flat bottom."""
    inner = [(max(r - wall, 0.0), z + (wall if i == 0 else 0)) for i, (r, z) in enumerate(outer)]
    return [(0, 0)] + outer + list(reversed(inner[1:])) + [(0, wall)]


def models():
    m = {}
    # Existing examples.
    m["funnel"] = extrude(Point(0, 0).buffer(52, 64).difference(Point(0, 0).buffer(10, 64)), 12)
    m["funnel"] = union(m["funnel"], revolve([(10, 12), (40, 12), (16, 34), (10, 34), (10, 12)]))
    m["dome"] = revolve([(0, 0), (45, 0)] + [(45 * math.cos(a), 30 * math.sin(a)) for a in np.linspace(0, math.pi / 2, 24)][1:])
    ribs = [box(4, 80, 30, (x, 0, 0)) for x in range(-36, 40, 8)]
    m["ribbed"] = union(box(80, 80, 6), *ribs)
    m["flared"] = revolve(shell_profile([(30, 0), (70, 60)], 2.4))
    m["bowl"] = revolve(shell_profile([(70, 0), (35, 50)], 2.4))
    m["torus"] = trimesh.creation.torus(major_radius=30, minor_radius=12, major_sections=96, minor_sections=48)
    m["torus"].apply_translation((0, 0, 12))
    arm = box(160, 16, 12)
    m["bracket"] = diff(union(arm, box(16, 50, 12, (-72, 17, 0))), cyl(3.3, 30, (60, 0, -5)), cyl(3.3, 30, (-72, 30, -5)))
    m["strong"] = diff(union(box(60, 20, 40), cyl(14, 40, (30, 0, 0))), cyl(6.5, 50, (30, 0, -5)))
    m["shelf"] = union(box(60, 10, 60), box(60, 40, 6, (0, 25, 54)))
    m["lwpla"] = extrude(Polygon([(0, 0), (160, 0), (150, 18), (20, 24)]).buffer(2), 10)
    # New examples.
    vase = [(30 + 8 * math.sin(z / 18), z) for z in np.linspace(0, 160, 40)]
    m["vase"] = revolve([(0, 0)] + vase + [(0, 160)])
    m["draft"] = diff(box(60, 40, 30), box(40, 20, 40, (0, 0, 8)))
    m["fine"] = union(cyl(8, 2), *[cyl(1.2 + 0.4 * i, 4 + 3 * i, (-20 + 8 * i, 0, 2)) for i in range(6)])
    m["box"] = diff(box(80, 60, 40), box(76, 56, 40, (0, 0, 2)))
    housing = diff(box(90, 60, 30), box(86, 56, 30, (0, 0, 2)))
    bosses = [cyl(3.5, 10, (x, y, 2)) for x in (-38, 38) for y in (-23, 23)]
    m["housing"] = diff(union(housing, *bosses), *[cyl(1.3, 20, (x, y, 3)) for x in (-38, 38) for y in (-23, 23)])
    teeth = 18
    gear = unary_union([Point(0, 0).buffer(24, 64)] + [
        Polygon([(24 * math.cos(a - 0.08), 24 * math.sin(a - 0.08)), (30 * math.cos(a - 0.04), 30 * math.sin(a - 0.04)),
                 (30 * math.cos(a + 0.04), 30 * math.sin(a + 0.04)), (24 * math.cos(a + 0.08), 24 * math.sin(a + 0.08))])
        for a in np.linspace(0, 2 * math.pi, teeth, endpoint=False)])
    m["mech"] = diff(extrude(gear, 12), cyl(4, 30, (0, 0, -5)))
    m["voron"] = diff(union(box(40, 40, 6), box(6, 40, 30, (-17, 0, 0))), cyl(1.6, 20, (8, 8, -5)), cyl(1.6, 20, (8, -8, -5)))
    star = Polygon([(40 * math.cos(a) if i % 2 == 0 else 18 * math.cos(a), 40 * math.sin(a) if i % 2 == 0 else 18 * math.sin(a))
                    for i, a in enumerate(np.linspace(math.pi / 2, math.pi / 2 + 2 * math.pi, 10, endpoint=False))])
    # Solid: the preset itself leaves only three walls and one bottom layer, a channel for the LED strip.
    m["neon"] = extrude(star, 20)
    arc = [(150 * math.cos(a), 150 * math.sin(a)) for a in np.linspace(0.3, math.pi - 0.3, 40)]
    fender = Polygon(arc + [(p[0] * 0.985, p[1] * 0.985) for p in reversed(arc)])
    m["fender"] = extrude(fender, 120)
    m["large"] = diff(box(400, 120, 60), box(380, 100, 60, (0, 0, 4)))
    m["light"] = union(*[box(140, 6, 6, (0, y, 0)) for y in (-40, 40)], *[box(6, 86, 6, (x, 0, 0)) for x in (-67, 0, 67)])
    m["tpu"] = diff(cyl(25, 10), cyl(15, 20, (0, 0, -5)))
    m["watertight"] = revolve(shell_profile([(35, 0), (40, 80)], 2.0))
    m["smooth"] = box(100, 60, 4)
    m["tree"] = union(cyl(6, 50), box(70, 8, 6, (0, 0, 50)), cyl(10, 4, (30, 0, 56)))
    m["wave"] = cyl(45, 6, sections=128)   # coaster: the wave top surface as a texture
    # Two pillars with a beam: the cap overhangs 15 mm outside, the beam bridges 40 mm between them.
    m["lean"] = union(box(15, 15, 20, (-27.5, 0, 0)), box(15, 15, 20, (27.5, 0, 0)), box(100, 15, 4, (0, 0, 20)))
    m["halfwall"] = revolve([(0, 0), (30, 0), (12, 40), (0, 40)], sections=128)   # cone: sloped walls, steps halved
    m["belt-series"] = diff(box(40, 30, 15), cyl(6, 30, (0, 0, -5)))
    m["belt-plates"] = box(80, 50, 3)
    m["belt-long"] = box(600, 20, 10)
    grid = unary_union([Polygon([(x, 0), (x + 1.2, 0), (x + 1.2, 200), (x, 200)]) for x in range(0, 200, 10)]
                       + [Polygon([(0, y), (200, y), (200, y + 1.2), (0, y + 1.2)]) for y in range(0, 200, 10)])
    m["belt-cloth"] = extrude(grid, 1.0)
    return m


def main():
    os.makedirs(OUT, exist_ok=True)
    for name, mesh in models().items():
        mesh.apply_translation((-mesh.bounds[0][0], -mesh.bounds[0][1], -mesh.bounds[0][2]))
        path = os.path.join(OUT, name + ".stl")
        mesh.export(path)
        print(f"{name:12s} {'watertight' if mesh.is_watertight else 'OPEN':10s} {os.path.getsize(path) // 1024:5d} kB  "
              f"{' x '.join(f'{v:.0f}' for v in mesh.extents)} mm")


if __name__ == "__main__":
    main()
