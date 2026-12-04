#!/usr/bin/env python3
"""Exports the [r]evo Book for revo3d.pl: the book's pages plus, for each language, book-settings-<lang>.json, the
manual of every setting that the slicer otherwise sends to the page itself. The pages, groups and options come in
the order of the settings tabs (TabPrint, TabFilament, TabPrinter in src/slic3r/GUI/Tab.cpp), with each option's
label, tooltip, unit and mode from src/libslic3r/PrintConfig.cpp, translated from the slicer's catalogs.

    python3 scripts/book/export_site.py [out_dir]      # default: build/revo3d-book

The output is a self-contained folder to put on the website, e.g. revo3d.pl/<lang>/book/ pointing at
index.html?lang=<lang>.
"""

import json
import os
import re
import shutil
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
LANGS = ["pl", "en", "de", "fr", "es", "cs"]
TABS = [("print", "TabPrint::build()"), ("filament", "TabFilament::build()"), ("printer", "TabPrinter::build_fff()")]
TAB_TITLES = {"print": "Process", "filament": "Filament", "printer": "Printer"}
MODES = {"comSimple": "simple", "comAdvanced": "advanced", "comDevelop": "develop"}


def unescape(s):
    """A C++ string literal's escapes: \\n, \\t, \\uXXXX, \\" and \\\\; any other escaped character stands for itself."""
    return re.sub(r"\\(u[0-9a-fA-F]{4}|.)", lambda m: chr(int(m.group(1)[1:], 16)) if len(m.group(1)) == 5 and m.group(1)[0] == "u"
                  else {"n": "\n", "t": "\t"}.get(m.group(1), m.group(1)), s)


def read(path):
    with open(os.path.join(ROOT, path), encoding="utf-8") as f:
        return f.read()


def option_defs():
    """key -> {label, full_label, tooltip, sidetext, mode} from PrintConfig.cpp (strings joined across lines)."""
    src = read("src/libslic3r/PrintConfig.cpp")
    defs = {}
    for m in re.finditer(r'def\s*=\s*this->add(?:_nullable)?\("([a-z0-9_]+)"[^;]*;(.*?)(?=def\s*=\s*this->add|\Z)', src, re.S):
        key, body = m.group(1), m.group(2)

        def field(name):
            f = re.search(r"def->" + name + r"\s*=\s*(?:L|_L|L_CONTEXT)?\(?((?:\s*(?:u8)?\"(?:[^\"\\]|\\.)*\"\s*)+)", body)
            if not f:
                return ""
            return "".join(unescape(s) for s in re.findall(r'"((?:[^"\\]|\\.)*)"', f.group(1)))

        mode = re.search(r"def->mode\s*=\s*(com\w+)", body)
        defs[key] = {"label": field("label"), "full_label": field("full_label"), "tooltip": field("tooltip"),
                     "sidetext": field("sidetext"), "mode": MODES.get(mode.group(1), "advanced") if mode else "simple"}
    return defs


def tab_layout(signature):
    """[(page, [(group, [keys])])] in the order the tab builds them."""
    src = read("src/slic3r/GUI/Tab.cpp")
    start = src.index("void " + signature)
    depth, i = 0, src.index("{", start)
    for j in range(i, len(src)):
        depth += src[j] == "{"
        depth -= src[j] == "}"
        if depth == 0:
            body = src[i:j]
            break
    body = re.sub(r"//[^\n]*", "", body)
    pages, page, group = [], None, None
    for m in re.finditer(r'add_options_page\(L\("([^"]+)"\)|new_optgroup\(L\("([^"]+)"\)|append_single_option_line\("([a-z0-9_]+)"', body):
        if m.group(1):
            page = (m.group(1), [])
            pages.append(page)
            group = None
        elif m.group(2) and page:
            group = (m.group(2), [])
            page[1].append(group)
        elif m.group(3) and group is not None:
            group[1].append(m.group(3))
    return pages


def catalog(lang):
    if lang == "en":
        return {}
    po = read(f"localization/i18n/{lang}/OrcaSlicer_{lang}.po")
    out = {}
    for m in re.finditer(r'(?:msgctxt "[^"]*"\n)?msgid ((?:"(?:[^"\\]|\\.)*"\n)+)msgstr ((?:"(?:[^"\\]|\\.)*"\n)+)', po + "\n"):
        if m.group(0).startswith("msgctxt"):
            continue
        join = lambda s: "".join(unescape(p) for p in re.findall(r'"((?:[^"\\]|\\.)*)"', s))  # noqa: E731
        msgid, msgstr = join(m.group(1)), join(m.group(2))
        if msgstr:
            out[msgid] = msgstr
    return out


def export(out):
    defs = option_defs()
    layouts = {t: tab_layout(sig) for t, sig in TABS}
    if os.path.exists(out):
        shutil.rmtree(out)
    shutil.copytree(os.path.join(ROOT, "resources", "web", "book"), out)
    for lang in LANGS:
        tr = catalog(lang)
        t = lambda s: tr.get(s, s) if s else s  # noqa: E731
        tabs = []
        for tab, _ in TABS:
            pages = []
            for page, groups in layouts[tab]:
                gs = []
                for group, keys in groups:
                    opts = []
                    for k in keys:
                        d = defs.get(k)
                        if not d:
                            continue
                        label = d["label"] or d["full_label"] or k
                        opts.append({"key": k, "label": t(label), "label_en": label, "tooltip": t(d["tooltip"]),
                                     "sidetext": t(d["sidetext"]), "mode": d["mode"]})
                    if opts:
                        gs.append({"title": t(group), "title_en": group, "options": opts})
                if gs:
                    pages.append({"title": t(page), "title_en": page, "groups": gs})
            tabs.append({"type": tab, "title": t(TAB_TITLES[tab]), "pages": pages})
        with open(os.path.join(out, f"book-settings-{lang}.json"), "w", encoding="utf-8") as f:
            json.dump(tabs, f, ensure_ascii=False)
        n = sum(len(g["options"]) for tb in tabs for p in tb["pages"] for g in p["groups"])
        print(f"{lang}: {n} settings")


if __name__ == "__main__":
    export(sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "revo3d-book"))
