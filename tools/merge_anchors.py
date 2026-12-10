#!/usr/bin/env python3
"""Merges hat-line contributions (files from the web editor's "export my changes") into anchors.json.

Usage: merge_anchors.py <anchors.json> <patch.json> [<patch.json> …] [--apply]

A patch holds only what its author changed compared to the published anchors.json ("base" = date
of that publication): whole families (all their lines + pose), sprite settings and sprite-frame
exceptions. Merging works per family:
  - a family nobody else touched since the patch's base is taken over as it is;
  - a family that was changed here after the base (compared with the published copy that
    release/web_editor.py keeps in release/web/published/) or by an earlier patch in the same run
    is a CONFLICT: listed, not applied – compare both in the editor and decide by feel;
  - null = the contributor reset the family (removed it).
Without --apply only a report is printed. With --apply anchors.json is rewritten (a backup
anchors.json.bak-<date> is kept) and the author goes into each family's "by" list.

Patches carry only lines, not the family's member sprites. Like the editor does on saving, the
member list ("familyMembers": which sprites, played forwards or backwards) is taken from the
current grouping in editor/data.js – without it, tools/coverage.py would not count the family.

Hat lines are a matter of taste (worm animations are hand-drawn and ambiguous), so a conflict is
never solved automatically.
"""
import json
import shutil
import sys
from datetime import date
from pathlib import Path


def editor_members():
    """family id → [[sprite, direction], …] from editor/data.js ("window.X = {…};")."""
    js = (Path(__file__).resolve().parent.parent / "editor" / "data.js").read_text()
    data = json.loads(js.split("=", 1)[1].rstrip().rstrip(";"))
    return {f["id"]: f["members"] for f in data["families"]}


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    apply = "--apply" in sys.argv
    if len(args) < 2:
        sys.exit(__doc__)
    target = Path(args[0])
    anchors = json.loads(target.read_text())
    members = editor_members()
    touched = set()                                   # families changed by a patch in this run
    report, taken = [], 0
    for pf in args[1:]:
        patch = json.loads(Path(pf).read_text())
        if patch.get("format") != "wkhatfun-anchors-patch" or patch.get("version") != anchors.get("version"):
            report.append(f"{pf}: not a patch for anchors v{anchors.get('version')} – skipped")
            continue
        who = (patch.get("author") or "anonymous").strip()[:40]
        base = patch.get("base")
        fams = anchors.setdefault("families", {})
        pub = Path(__file__).resolve().parent.parent / "release/web/published" / f"anchors-{base}.json"
        if base and pub.exists():
            # family ids compared by their lines only (the public copy has no comments / marks)
            strip = lambda st: {k: {"line": l.get("line"), "confirmed": l.get("confirmed")}   # noqa: E731
                                for k, l in (st or {}).get("lines", {}).items()}
            old = json.loads(pub.read_text()).get("families", {})
            changed_since = {f for f in set(old) | set(fams) if strip(old.get(f)) != strip(fams.get(f))}
        else:
            changed_since = set()
            report.append(f"{pf}: published copy for base {base} not found – no conflict check against later local work")
        for fid, state in patch.get("families", {}).items():
            if fid in touched or fid in changed_since:
                report.append(f"CONFLICT {fid}: changed here since {base or '?'} – {who}'s version not applied")
                continue
            touched.add(fid)
            taken += 1
            if state is None:
                fams.pop(fid, None)
                anchors.get("familyMembers", {}).pop(fid, None)
                report.append(f"reset    {fid} by {who}")
            else:
                by = list(dict.fromkeys((fams.get(fid) or {}).get("by", []) + [who]))
                fams[fid] = dict(state, by=by)
                if fid in members:
                    anchors.setdefault("familyMembers", {})[fid] = members[fid]
                else:
                    report.append(f"WARNING  {fid}: not a family in editor/data.js – no member list, check by hand")
                n = sum(1 for l in state.get("lines", {}).values() if l.get("confirmed"))
                report.append(f"take     {fid} by {who}: {len(state.get('lines', {}))} lines, {n} confirmed")
        for key in ("sprites", "frames"):
            for k, v in patch.get(key, {}).items():
                if v is None:
                    anchors.setdefault(key, {}).pop(k, None)
                else:
                    anchors.setdefault(key, {})[k] = v
                report.append(f"{key[:-1]:8} {k} by {who}")
    print("\n".join(report) or "nothing to merge")
    print(f"{taken} families {'merged' if apply else 'would be merged'}")
    if apply and taken:
        shutil.copy2(target, target.with_name(f"{target.name}.bak-{date.today()}"))
        target.write_text(json.dumps(anchors, indent=1, ensure_ascii=False))
        print(f"{target} written – next: tools/export_anchors.py, check in game, export to the public repo")


if __name__ == "__main__":
    main()
