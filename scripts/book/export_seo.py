#!/usr/bin/env python3
"""Content of the [r]evo Book as data for static pages on revo3d.pl: one JSON per language with every feature
chapter, example preset and setting (label, what it changes, examples "you type -> you get"), so the website can
build one indexable page per item. The interactive book stays at /book/app/.

    python3 scripts/book/export_seo.py <out_dir>      # writes <out_dir>/<lang>.json
"""

import json
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import export_site  # noqa: E402

BOOK = os.path.join(export_site.ROOT, "resources", "web", "book")

LOAD = r"""
const fs = require("fs"), path = require("path"), vm = require("vm"), dir = process.argv[1];
global.BOOK_TEXT = {};
const run = f => vm.runInThisContext(fs.readFileSync(path.join(dir, f), "utf8"), {filename: f});
run("book-data.js"); run("book-settings.js");
for (const l of BOOK.langs) run(path.join("lang", l + ".js"));
console.log(JSON.stringify({book: {langs: BOOK.langs, apps: BOOK.apps, shapes: BOOK.shapes, features: BOOK.features,
  presets: BOOK.presets, settings: BOOK.settings, revoKeys: BOOK.revoKeys, words: BOOK.words}, text: BOOK_TEXT}));
"""


def slug(s):
    s = s.lower().replace("_", "-")
    return re.sub(r"[^a-z0-9-]+", "-", s).strip("-")


def main(out):
    data = json.loads(subprocess.run(["node", "-e", LOAD, BOOK], capture_output=True, text=True, check=True).stdout)
    book, texts = data["book"], data["text"]
    defs = export_site.option_defs()
    layouts = {t: export_site.tab_layout(sig) for t, sig in export_site.TABS}
    os.makedirs(out, exist_ok=True)
    for lang in book["langs"]:
        T = lambda k: texts[lang].get(k, texts["en"].get(k, ""))  # noqa: E731
        tr = export_site.catalog(lang)
        po = lambda s: tr.get(s, s) if s else s  # noqa: E731

        def val(v):
            if v == "":
                return T("w.empty")
            if v in book["words"]:
                return T("w." + v)
            v = v.replace("-", "−", 1) if v.startswith("-") else v
            return v if lang == "en" else re.sub(r"(\d)\.(\d)", r"\1,\2", v)

        def label(k):
            d = defs.get(k, {})
            return po(d.get("label") or d.get("full_label") or k)

        features = []
        for f in book["features"]:
            features.append({
                "id": f["id"], "slug": f["id"], "level": f["level"], "apps": [T("app." + a) for a in f["apps"]],
                "title": T(f"f.{f['id']}.title"), "lead": T(f"f.{f['id']}.lead"), "when": T(f"f.{f['id']}.when"),
                "how": T(f"f.{f['id']}.how") if f.get("how") else "",
                "limits": [T(f"f.{f['id']}.limit.{i}") for i in range(f["limits"])],
                "img": f["img"], "caption": T("img." + f["img"]) + " " + T("ui.legend"),
                "keys": [{"key": k["k"], "slug": slug(k["k"]), "label": label(k["k"]), "why": T(f"f.{f['id']}.{k['k']}.why"),
                          "ex": [[val(v), T(f"f.{f['id']}.{k['k']}.ex.{i}")] for i, v in enumerate(k["ex"])]} for k in f["keys"]],
            })
        presets = []
        for p in book["presets"]:
            presets.append({
                "id": p["id"], "slug": p["id"], "name": p["name"], "level": p["level"], "shape": T("shape." + p["shape"]),
                "apps": [T("app." + a) for a in p["apps"]], "title": T(f"p.{p['id']}.title"), "models": T(f"p.{p['id']}.models"),
                "why": T(f"p.{p['id']}.why"), "tip": T(f"p.{p['id']}.tip") if p.get("tip") else "",
                "img": p["img"], "caption": T("img." + p["img"]), "features": p["features"],
                "changes": [[label(k), slug(k), T(f"p.{p['id']}.{k}.v") if v == "*" else val(v)] for k, v in p["changes"]],
            })
        tabs = []
        for tab, _ in export_site.TABS:
            pages = []
            for page, groups in layouts[tab]:
                gs = []
                for group, keys in groups:
                    items = []
                    for k in keys:
                        d = defs.get(k)
                        if not d:
                            continue
                        own = book["settings"].get(k)
                        fid = book["revoKeys"].get(k)
                        ex, what = [], T(f"s.{k}.what")
                        if own:
                            ex = [[val(v), T(f"s.{k}.ex.{i}")] for i, v in enumerate(own["ex"])]
                        elif fid:
                            fk = next((x for x in next(f for f in book["features"] if f["id"] == fid)["keys"] if x["k"] == k), None)
                            if fk:
                                what = T(f"f.{fid}.{k}.why")
                                ex = [[val(v), T(f"f.{fid}.{k}.ex.{i}")] for i, v in enumerate(fk["ex"])]
                        items.append({"key": k, "slug": slug(k), "label": label(k), "tooltip": po(d["tooltip"]), "unit": po(d["sidetext"]),
                                      "mode": d["mode"], "what": what, "ex": ex, "feature": fid or ""})
                    if items:
                        gs.append({"title": po(group), "settings": items})
                if gs:
                    pages.append({"slug": f"{tab}-{slug(page)}", "title": po(page), "groups": gs})
            tabs.append({"type": tab, "title": po(export_site.TAB_TITLES[tab]), "pages": pages})
        ui = {k[3:]: v for k, v in {**texts["en"], **texts[lang]}.items() if k.startswith("ui.")}
        with open(os.path.join(out, f"{lang}.json"), "w", encoding="utf-8") as f:
            json.dump({"lang": lang, "ui": ui, "features": features, "presets": presets, "tabs": tabs}, f, ensure_ascii=False)
        n = sum(len(g["settings"]) for t in tabs for p in t["pages"] for g in p["groups"])
        print(f"{lang}: {len(features)} features, {len(presets)} presets, {n} settings")


if __name__ == "__main__":
    main(sys.argv[1])
