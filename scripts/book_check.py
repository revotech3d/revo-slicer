#!/usr/bin/env python3
"""Checks the texts of the [r]evo Book (resources/web/book): every language file has every text id the structure
uses, no language has ids the others lack, and every drawing exists.

    python3 scripts/book_check.py

Exit code 1 lists what is missing. Needs Node.js, which runs the book's own data files.
"""

import json
import os
import subprocess
import sys

BOOK = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "resources", "web", "book")

# Loads the structure and the language files exactly as the page does and lists the ids the structure needs.
NODE = r"""
const fs = require("fs"), path = require("path"), dir = process.argv[1];
global.BOOK_TEXT = {};
const run = f => require("vm").runInThisContext(fs.readFileSync(path.join(dir, f), "utf8"), {filename: f});
run("book-data.js"); run("book-settings.js");
for (const l of BOOK.langs) run(path.join("lang", l + ".js"));
const need = [], imgs = new Set();
BOOK.apps.forEach(a => need.push("app." + a));
BOOK.shapes.forEach(s => need.push("shape." + s));
BOOK.words.concat(["empty"]).forEach(w => need.push("w." + w));  // "empty" names an example value ""
BOOK.features.forEach(f => {
  ["title", "lead", "when"].forEach(x => need.push(`f.${f.id}.${x}`));
  if (f.how) need.push(`f.${f.id}.how`);
  for (let i = 0; i < f.limits; ++i) need.push(`f.${f.id}.limit.${i}`);
  f.keys.forEach(k => { need.push(`f.${f.id}.${k.k}.why`); k.ex.forEach((_, i) => need.push(`f.${f.id}.${k.k}.ex.${i}`)); });
  [f.img].concat(f.imgs || []).forEach(i => imgs.add(i));
});
BOOK.presets.forEach(p => {
  ["title", "models", "why"].forEach(x => need.push(`p.${p.id}.${x}`));
  if (p.tip) need.push(`p.${p.id}.tip`);
  if (p.detail) { need.push(`p.${p.id}.detailTitle`); for (let i = 0; i < p.detail; ++i) need.push(`p.${p.id}.d.${i}`); }
  p.changes.forEach(c => { if (c[1] === "*") need.push(`p.${p.id}.${c[0]}.v`); });
  imgs.add(p.img);
});
Object.entries(BOOK.settings).forEach(([k, s]) => {
  s.ex.forEach((_, i) => need.push(`s.${k}.ex.${i}`));
  if (s.img) imgs.add(s.img);
});
imgs.forEach(i => need.push("img." + i));
console.log(JSON.stringify({langs: BOOK.langs, need, imgs: [...imgs], text: BOOK_TEXT}));
"""


def main():
    out = subprocess.run(["node", "-e", NODE, BOOK], capture_output=True, text=True)
    if out.returncode:
        sys.exit(out.stderr)
    out = out.stdout
    data = json.loads(out)
    errors = []
    ui = {k for k in data["text"]["en"] if k.startswith("ui.")}
    need = set(data["need"]) | ui
    for lang in data["langs"]:
        have = set(data["text"].get(lang, {}))
        for k in sorted(need - have):
            errors.append(f"{lang}: missing {k}")
        for k in sorted(have - need):
            if not k.startswith("s.") or not k.endswith(".what"):
                errors.append(f"{lang}: unused {k}")
        for k, v in data["text"].get(lang, {}).items():
            if not str(v).strip():
                errors.append(f"{lang}: empty {k}")
    for img in data["imgs"]:
        if not os.path.isfile(os.path.join(BOOK, "img", img)):
            errors.append(f"missing drawing img/{img}")
    for e in errors:
        print(e)
    print(f"{len(data['need']) + len(ui)} texts in {len(data['langs'])} languages: " + ("OK" if not errors else f"{len(errors)} problems"))
    sys.exit(1 if errors else 0)


if __name__ == "__main__":
    main()
