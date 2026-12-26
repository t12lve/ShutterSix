"""Writes THIRD-PARTY.txt: every crate of the program on Windows, macOS and Linux, with its licence text, plus the fonts and the names.

    python tools/notices.py          (run it after a change of Cargo.lock)
"""
import json, pathlib, re, subprocess

ROOT = pathlib.Path(__file__).resolve().parent.parent
meta = json.loads(subprocess.run(["cargo", "metadata", "--format-version", "1", "--locked"], cwd=ROOT, capture_output=True, check=True).stdout)
packages = {p["id"]: p for p in meta["packages"]}
nodes = {n["id"]: n for n in meta["resolve"]["nodes"]}

# What goes in the program: normal dependencies only, not those of the build or of the tests.
used, todo = set(), [i for i in meta["workspace_members"]]
while todo:
    i = todo.pop()
    if i in used:
        continue
    used.add(i)
    todo += [d["pkg"] for d in nodes[i]["deps"] if any(k["kind"] is None for k in d["dep_kinds"])]

texts, listed, without = {}, [], []
for p in sorted((packages[i] for i in used - set(meta["workspace_members"])), key=lambda p: p["name"]):
    label = f'{p["name"]} {p["version"]}'
    listed.append(f'{label}: {p["license"] or "see its licence file"}')
    folder = pathlib.Path(p["manifest_path"]).parent
    files = sorted(f for f in folder.iterdir() if f.is_file() and re.match(r"(licen[cs]e|copying|notice|unlicense)", f.name, re.I))
    if not files:
        without.append(f'{label}: {p["license"]}, {p["repository"] or "no address"}')
    for f in files:
        body = f.read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n").strip()
        texts.setdefault(re.sub(r"\s+", " ", body), [body, []])[1].append(label)

line = "\n" + "=" * 78 + "\n"
own = [("Names of the characters that nobody tried: Kerosene", ROOT / "tools/LICENSE-Kerosene.txt"), ("Typeface Archivo", ROOT / "ui/fonts/OFL-Archivo.txt"), ("Typeface Bebas Neue", ROOT / "ui/fonts/OFL-BebasNeue.txt")]
out = ["ShutterSix Companion uses the work of other people. Thank you.\n"]
out += [f"{line}{title}{line}{path.read_text(encoding='utf-8').strip()}\n" for title, path in own]
out.append(f"{line}Rust crates ({len(listed)}){line}" + "\n".join(listed) + "\n")
if without:
    out.append(f"{line}Crates that carry no licence file (their licence and their address){line}" + "\n".join(without) + "\n")
out += [f"{line}{', '.join(sorted(set(names)))}{line}{body}\n" for body, names in sorted(texts.values(), key=lambda t: t[1][0])]
(ROOT / "THIRD-PARTY.txt").write_text("".join(out), encoding="utf-8", newline="\n")
print(len(listed), "crates,", len(texts), "texts,", len(without), "without a file,", (ROOT / "THIRD-PARTY.txt").stat().st_size, "bytes")
