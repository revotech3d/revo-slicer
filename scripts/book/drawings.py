#!/usr/bin/env python3
"""Drawings of the [r]evo features for the book, without any text: each one sets the plain way (left, grey) beside
the [r]evo way (right, blue) on the book's dark sky. Captions stay in the language files (img.<file>).

    python3 scripts/book/drawings.py
"""

import math
import os

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from matplotlib.patches import Polygon, Rectangle, Circle, FancyArrow
from mpl_toolkits.mplot3d.art3d import Poly3DCollection

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "resources", "web", "book", "img")
BG, GREY, BLUE, LIGHT, AMBER, RED = "#04070c", "#5d6875", "#5aa0ff", "#a9cdff", "#ffb547", "#ff5a5a"


def canvas(w=10, h=5.6):
    fig = plt.figure(figsize=(w, h), dpi=110)
    fig.patch.set_facecolor(BG)
    return fig


def pair(fig):
    axes = [fig.add_axes([0.03, 0.06, 0.44, 0.88]), fig.add_axes([0.53, 0.06, 0.44, 0.88])]
    for a in axes:
        a.set_facecolor(BG)
        a.set_aspect("equal")
        a.axis("off")
    fig.add_artist(plt.Line2D([0.5, 0.5], [0.1, 0.9], color="#1c2430", lw=1.2))
    return axes


def save(fig, name):
    fig.savefig(os.path.join(OUT, name), facecolor=BG, pil_kwargs={"quality": 84})
    plt.close(fig)
    print(name)


def surface(x):
    return 18 + 22 * np.exp(-((x - 50) / 26) ** 2)


def nonplanar():
    fig = canvas()
    left, right = pair(fig)
    x = np.linspace(0, 100, 400)
    top = surface(x)
    for ax, flat in ((left, True), (right, False)):
        ax.set_xlim(-4, 104)
        ax.set_ylim(-4, 46)
        h = 1.6
        if flat:
            for z in np.arange(0, 42, h):
                inside = top >= z + h
                if not inside.any():
                    continue
                xs = x[inside]
                ax.add_patch(Rectangle((xs.min(), z), xs.max() - xs.min(), h * 0.92, color=GREY, lw=0))
        else:
            for z in np.arange(0, 16, h):
                ax.add_patch(Rectangle((0, z), 100, h * 0.92, color="#2e4a73", lw=0))
            for k in range(1, 6):
                lo = 16 + (k - 1) * (top - 16) / 5
                hi = 16 + k * (top - 16) / 5
                ax.fill_between(x, lo, hi - 0.25, color=BLUE if k == 5 else "#3d6fb3", lw=0)


    save(fig, "nonplanar.jpg")


def conical():
    fig = canvas()
    left, right = pair(fig)
    for ax, cone in ((left, False), (right, True)):
        ax.set_xlim(-60, 60)
        ax.set_ylim(-4, 62)
        wall = lambda z: 18 + z * math.tan(math.radians(50))  # noqa: E731
        for z in np.arange(0, 50, 2.5):
            if cone:
                tilt = math.tan(math.radians(12.8))
                for s in (-1, 1):
                    r0 = wall(z) - 3
                    pts = [(s * 0, z), (s * r0, z - r0 * tilt * 0 + (r0 - 18) * tilt), (s * (r0 + 3), z + (r0 - 15) * tilt),
                           (s * (r0 + 3), z + (r0 - 15) * tilt + 2.2), (s * r0, z + (r0 - 18) * tilt + 2.2)]
                    ax.add_patch(Polygon([(s * (wall(z) - 3), z + (wall(z) - 21) * tilt), (s * wall(z), z + (wall(z) - 18) * tilt),
                                          (s * wall(z), z + (wall(z) - 18) * tilt + 2.2), (s * (wall(z) - 3), z + (wall(z) - 21) * tilt + 2.2)],
                                         color=BLUE, lw=0))
            else:
                for s in (-1, 1):
                    ax.add_patch(Rectangle((s * wall(z) - (3 if s > 0 else 0), z), 3, 2.2, color=GREY, lw=0))
                    if wall(z) > 22:
                        ax.add_patch(Rectangle((s * (wall(z) - 1.5) if s > 0 else -wall(z) - 4, 0), 4, z, color="#2a2f36", lw=0, alpha=.35))
        ax.add_patch(Rectangle((-20, -3), 40, 3, color=BLUE if cone else GREY, lw=0))
        if not cone:
            for s in (-1, 1):
                ax.plot([s * 46, s * 52], [55, 49], color=RED, lw=3)
                ax.plot([s * 46, s * 52], [49, 55], color=RED, lw=3)
    save(fig, "conical.jpg")


def lamellae():
    fig = canvas()
    left, right = pair(fig)
    for ax, bridged in ((left, False), (right, True)):
        ax.set_xlim(-2, 102)
        ax.set_ylim(-4, 50)
        ax.add_patch(Rectangle((0, 0), 100, 8, color="#2e4a73" if bridged else GREY, lw=0))
        for i in range(9):
            x0 = 4 + i * 11
            ax.add_patch(Rectangle((x0, 8), 5, 30, color=("#3d6fb3" if bridged else GREY), lw=0))
            if not bridged:
                ax.add_patch(Circle((x0 + 2.5, 41), 1.2, color=AMBER))
        if bridged:
            xs = np.linspace(4, 97, 200)
            ax.fill_between(xs, 38, 38 + 3 + 2 * np.sin((xs - 4) / 93 * math.pi), color=BLUE, lw=0)
    save(fig, "lamellae.jpg")


def along_part():
    fig = canvas()
    left, right = pair(fig)
    arm = [(0, 0), (90, 0), (90, 14), (0, 14)]
    for ax, along in ((left, False), (right, True)):
        ax.set_xlim(-6, 96)
        ax.set_ylim(-22, 36)
        ax.add_patch(Polygon(arm, fill=False, ec=BLUE if along else GREY, lw=2))
        if along:
            for y in np.arange(2, 13, 2):
                ax.plot([2, 88], [y, y], color=BLUE, lw=1.6)
        else:
            for c in np.arange(-14, 100, 4):
                xs = np.array([c, c + 14])
                ys = np.array([0, 14])
                xs = np.clip(xs, 1, 89)
                ax.plot(xs, ys if xs[1] - xs[0] > 13 else [0, xs[1] - xs[0]], color=GREY, lw=1.2)
        ax.add_patch(FancyArrow(45, 30, 0, -12, width=1.2, head_width=5, head_length=4, color=AMBER))
    save(fig, "along-part.jpg")


def staggered():
    fig = canvas()
    left, right = pair(fig)
    for ax, brick in ((left, False), (right, True)):
        ax.set_xlim(-2, 52)
        ax.set_ylim(-2, 40)
        for w in range(4):
            for z in range(9):
                dz = 2 if (brick and w % 2) else 0
                ax.add_patch(Rectangle((4 + w * 11, z * 4 + dz), 10, 3.6, color=BLUE if brick else GREY, lw=0))
        if not brick:
            ax.plot([2, 48], [20, 20], color=RED, lw=3)
        else:
            ax.plot([2, 15, 15, 26, 26, 37, 37, 48], [20, 20, 22, 22, 20, 20, 22, 22], color=AMBER, lw=2.4)
    save(fig, "staggered.jpg")


def wave():
    fig = canvas()
    left, right = pair(fig)
    x = np.linspace(0, 100, 300)
    for ax, wavy in ((left, False), (right, True)):
        ax.set_xlim(-2, 102)
        ax.set_ylim(-2, 40)
        for k in range(9):
            base = k * 4
            y = base + (1.6 * np.sin(x / 7) if (wavy and k % 2) else 0)
            ax.fill_between(x, y, y + 3.4, color=BLUE if wavy else GREY, lw=0)
    save(fig, "wave.jpg")


def arc_overhangs():
    fig = canvas()
    left, right = pair(fig)
    for ax, arcs in ((left, False), (right, True)):
        ax.set_xlim(-10, 90)
        ax.set_ylim(-10, 60)
        ax.add_patch(Rectangle((0, 0), 10, 55, color="#2e4a73" if arcs else GREY, lw=0))
        if arcs:
            for r in np.arange(4, 60, 3):
                t = np.linspace(-math.pi / 2, math.pi / 2, 80)
                ax.plot(10 + r * np.cos(t) * 1.0, 27 + r * np.sin(t) * 0.45, color=BLUE, lw=1.6)
        else:
            xs = np.linspace(10, 70, 60)
            ax.plot(xs, 27 - 0.004 * (xs - 10) ** 2, color=GREY, lw=6)
            ax.plot([62, 72], [12, 22], color=RED, lw=3)
            ax.plot([62, 72], [22, 12], color=RED, lw=3)
    save(fig, "arc-overhangs.jpg")


def zones():
    fig = canvas()
    ax = fig.add_axes([0.04, 0.08, 0.92, 0.84])
    ax.set_facecolor(BG)
    ax.set_aspect("equal")
    ax.axis("off")
    ax.set_xlim(-5, 165)
    ax.set_ylim(-20, 50)
    wing = [(0, 0), (160, 0), (150, 18), (20, 24)]
    ax.add_patch(Polygon(wing, color="#2e4a73", lw=0))
    ax.add_patch(Polygon([(40, 0), (75, 0), (75, 21.5), (40, 22.7)], color=AMBER, alpha=.85, lw=0))
    ax.add_patch(Polygon([(110, 0), (135, 0), (137, 19), (110, 20)], color=BLUE, alpha=.9, lw=0))
    for x0 in (40, 75, 110, 135):
        ax.add_patch(Rectangle((x0 - 3, 0), 6, 22, color="white", alpha=.08, lw=0))
    xs = np.linspace(0, 160, 300)
    temp = 14 - 6 * np.exp(-((xs - 57) / 18) ** 6) + 4 * np.exp(-((xs - 123) / 13) ** 6)
    ax.plot(xs, temp - 26, color=LIGHT, lw=2.4)
    save(fig, "zones.jpg")


def adaptive_temp():
    fig = canvas()
    ax = fig.add_axes([0.05, 0.1, 0.9, 0.8])
    ax.set_facecolor(BG)
    ax.axis("off")
    t = np.linspace(0, 100, 800)
    flow = 0.25 + 0.75 * ((np.sin(t / 6) > 0.2) * 1.0)
    flow[(t > 60) & (t < 72)] = 0.12
    ax.fill_between(t, 0, flow * 40, step="mid", color="#2e4a73", lw=0)
    lead = 4
    target = np.interp(t + lead, t, flow)
    temp = np.zeros_like(t)
    temp[0] = target[0]
    for i in range(1, len(t)):
        rate = 0.05 if target[i] > temp[i - 1] else 0.03
        temp[i] = temp[i - 1] + np.clip(target[i] - temp[i - 1], -rate, rate)
    ax.plot(t, 46 + temp * 30, color=AMBER, lw=2.6)
    ax.plot(t, 46 + 0.6 * 30 + 0 * t, color=GREY, lw=1.6, ls="--")
    ax.set_xlim(0, 100)
    ax.set_ylim(-2, 82)
    save(fig, "adaptive-temp.jpg")


def motor_resonance():
    fig = canvas()
    ax = fig.add_axes([0.05, 0.12, 0.9, 0.78])
    ax.set_facecolor(BG)
    ax.axis("off")
    v = np.linspace(20, 250, 600)
    vib = 0.15 + 0.1 * np.sin(v / 9) ** 2
    for c, w, h in ((45, 3, 1.6), (99, 4, 1.2), (180, 5, 0.9)):
        vib += h * np.exp(-((v - c) / w) ** 2)
        ax.add_patch(Rectangle((c - 2 * w, 0), 4 * w, 2.0, color=RED, alpha=.14, lw=0))
    ax.fill_between(v, 0, vib, color="#2e4a73", lw=0)
    ax.plot(v, vib, color=LIGHT, lw=1.6)
    for c, w in ((45, 3), (99, 4)):
        ax.annotate("", xy=(c - 2.3 * w, 0.35), xytext=(c, 0.35), arrowprops=dict(arrowstyle="->", color=BLUE, lw=2.2))
    ax.set_xlim(20, 250)
    ax.set_ylim(0, 2.0)
    save(fig, "motor-resonance.jpg")


def neon():
    fig = canvas()
    left, right = pair(fig)
    star = [(math.cos(a) * (40 if i % 2 == 0 else 18), math.sin(a) * (40 if i % 2 == 0 else 18))
            for i, a in enumerate(np.linspace(math.pi / 2, math.pi / 2 + 2 * math.pi, 10, endpoint=False))]
    for ax, glow in ((left, False), (right, True)):
        ax.set_xlim(-48, 48)
        ax.set_ylim(-44, 48)
        ax.add_patch(Polygon(star, color=GREY if not glow else "#0b1017", lw=0))
        if glow:
            for k, lw in enumerate((14, 9, 5)):
                ax.add_patch(Polygon(star, fill=False, ec=BLUE, lw=lw, alpha=(0.12, 0.25, 0.9)[k]))
            inner = [(x * 0.82, y * 0.82) for x, y in star]
            ax.add_patch(Polygon(inner, fill=False, ec=LIGHT, lw=2.5, ls=(0, (1, 2))))
    save(fig, "neon.jpg")


def main():
    os.makedirs(OUT, exist_ok=True)
    for f in (nonplanar, conical, lamellae, along_part, staggered, wave, arc_overhangs, zones, adaptive_temp, motor_resonance, neon):
        f()


if __name__ == "__main__":
    main()
