#!/usr/bin/env python3
"""Pictures of the sample models for the [r]evo Book: each resources/revo_models/<id>.stl drawn shaded on the book's
dark sky, without any text, to resources/web/book/img/model-<id>.jpg. Captions stay in the language files.

    python3 scripts/book/renders.py
"""

import os

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
import trimesh
from mpl_toolkits.mplot3d.art3d import Poly3DCollection

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "resources")
SRC = os.path.join(ROOT, "revo_models")
DST = os.path.join(ROOT, "web", "book", "img")
LIGHT = np.array([-0.4, -0.6, 0.7]) / np.linalg.norm([-0.4, -0.6, 0.7])


def render(stl, out):
    mesh = trimesh.load(stl)
    if len(mesh.faces) > 40000:
        mesh = mesh.simplify_quadric_decimation(face_count=40000)
    tri = mesh.vertices[mesh.faces]
    mesh.fix_normals()
    shade = np.abs(mesh.face_normals @ LIGHT)
    base = np.array([0.35, 0.63, 1.0])
    colours = np.clip(0.18 + 0.82 * shade[:, None] * base[None, :], 0, 1)

    fig = plt.figure(figsize=(8, 5), dpi=120)
    fig.patch.set_facecolor("#04070c")
    ax = fig.add_axes([0, 0, 1, 1], projection="3d")
    ax.set_facecolor("#04070c")
    ax.add_collection3d(Poly3DCollection(tri, facecolors=colours, edgecolors="none"))
    lo, hi = mesh.bounds
    c, r = (lo + hi) / 2, (hi - lo).max() / 2 * 0.95
    ax.set_xlim(c[0] - r, c[0] + r)
    ax.set_ylim(c[1] - r, c[1] + r)
    ax.set_zlim(c[2] - r, c[2] + r)
    ax.set_box_aspect((1, 1, 1))
    ax.view_init(elev=28, azim=-55)
    ax.set_axis_off()
    fig.savefig(out, facecolor=fig.get_facecolor(), pil_kwargs={"quality": 82})
    plt.close(fig)


def main():
    os.makedirs(DST, exist_ok=True)
    for name in sorted(os.listdir(SRC)):
        if name.endswith(".stl"):
            out = os.path.join(DST, "model-" + name[:-4] + ".jpg")
            render(os.path.join(SRC, name), out)
            print(out)


if __name__ == "__main__":
    main()
