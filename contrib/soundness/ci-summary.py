#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
"""One summary of the soundness kit's long runs on the CI.

    contrib/soundness/ci-summary.py <artifacts directory> <output directory>

Used by .github/workflows/soundness-long.yml. The artifacts directory holds
what the jobs uploaded, one directory per job: full-kit, fuzz-<target>-<run>,
mutants-shard-<n>. This script only reads what the kit's own scripts wrote
(steps.tsv, fuzz/summary.txt, mutants.out) and adds it up; it checks nothing
itself. It writes summary.md and summary.json to the output directory, and
the corpora and findings of the fuzzing runs of each target put together.

Exit status: 0 if every part is there and passed, 1 otherwise.
"""
import json
import os
import re
import sys
import tarfile
from pathlib import Path

TARGETS = ["verify_arbitrary", "verify_mutated", "decode"]
FUZZ_RUNS = 2
SHARDS = 8
OUTCOME_FILES = ["caught", "missed", "timeout", "unviable"]


def find(root, name):
    """The first file called `name` under `root`, or None."""
    if not root.is_dir():
        return None
    hits = sorted(root.rglob(name), key=lambda p: (len(p.parts), str(p)))
    return hits[0] if hits else None


def lines_of(path):
    if path is None or not path.is_file():
        return []
    return [l for l in path.read_text(errors="replace").splitlines() if l.strip()]


def full_kit(art, smoke):
    out = {"present": False, "ok": False, "rows": [], "notes": [], "block": {}}
    d = art / "full-kit"
    steps = find(d, "steps.tsv")
    if steps is None:
        out["notes"].append("no results from the full-kit job (steps.tsv is missing)")
        return out
    out["present"] = True
    for l in steps.read_text(errors="replace").splitlines():
        f = (l.split("\t") + [""] * 5)[:5]
        out["rows"].append({"name": f[0], "result": f[1], "seconds": f[2], "what": f[3], "detail": f[4]})
    head = lines_of(find(d, "summary.txt"))
    out["header"] = head[:5]
    out["result_line"] = next((l for l in head if l.startswith("RESULT:")), "")
    out["totals_line"] = next((l for l in head if l.startswith("passed ")), "")
    by_result = {}
    for r in out["rows"]:
        by_result.setdefault(r["result"], []).append(r["name"])
    out["failed"] = by_result.get("FAIL", [])
    allowed = {"fuzz", "mutants"} | ({"full-block"} if smoke else set())
    out["skipped_unexpected"] = [n for n in by_result.get("SKIP", []) if n not in allowed]
    names = {r["name"] for r in out["rows"]}
    if not smoke and "full-block" not in names:
        out["notes"].append("the kit did not reach the full-block row")
    log = find(d, "full-block.log")
    if log is not None:
        text = log.read_text(errors="replace")
        b = out["block"]
        m = re.search(r"^n=(\S+)", text, re.M)
        b["batch"] = m.group(1) if m else ""
        # The log holds the output twice, one copy cut short, so a line can
        # run into the next: take only the word itself.
        m = re.search(r"verify: (Ok|Err)", text)
        b["verify"] = m.group(1) if m else ""
        m = re.search(r"VmHWM:\s*(\d+) kB", text)
        b["peak_memory_gb"] = round(int(m.group(1)) / 1048576, 2) if m else None
        m = re.search(r"proof (\d+) bytes", text)
        b["proof_bytes"] = int(m.group(1)) if m else None
        m = re.search(r"^\s*(setup .*check \S+)", text, re.M)
        b["times"] = m.group(1) if m else ""
    block_row = next((r for r in out["rows"] if r["name"] == "full-block"), None)
    block_ok = smoke or (block_row is not None and block_row["result"] == "PASS"
                         and str(out["block"].get("verify", "")).startswith("Ok"))
    out["ok"] = (not out["failed"] and not out["skipped_unexpected"] and not out["notes"]
                 and block_ok and out["result_line"].startswith("RESULT: PASS"))
    return out


def merge_tars(tars, dest_tar):
    """Puts the files of several tar archives into one. Files of a corpus are
    named after their content, so files of the same name are the same file."""
    seen = set()
    with tarfile.open(dest_tar, "w:gz") as dst:
        for t in tars:
            with tarfile.open(t, "r:gz") as src:
                for m in src:
                    if not m.isfile() or m.name in seen:
                        continue
                    seen.add(m.name)
                    dst.addfile(m, src.extractfile(m))
    return len(seen)


def fuzzing(art, outdir, smoke):
    out = {"targets": [], "ok": True, "notes": []}
    for t in TARGETS:
        row = {"target": t, "runs": [], "executions": 0, "seconds": 0, "crashes": 0, "ok": True}
        corpora, findings = [], []
        for h in range(1, FUZZ_RUNS + 1):
            d = art / f"fuzz-{t}-{h}"
            run = {"run": h, "result": "MISSING", "executions": 0, "seconds": 0, "crashes": 0,
                   "seed": "", "findings": 0, "corpus": 0}
            line = next((l.split() for l in lines_of(find(d, "summary.txt")) if l.split()[0] == t), None)
            if line and len(line) >= 5:
                run.update(executions=int(line[1]), seconds=int(line[2]), crashes=int(line[3]), result=line[4])
            log = find(d, f"{t}.log")
            if log is not None:
                text = log.read_text(errors="replace")
                m = re.search(r"Seed: (\d+)", text)
                run["seed"] = m.group(1) if m else ""
                for bad in ("FORGERY", "ACCEPTED A PROOF THAT IS NOT THE HONEST ONE"):
                    if bad in text:
                        run["result"] = "FAIL"
                        out["notes"].append(f"{t} run {h}: the log says \"{bad}\"")
            c = find(d, "corpus.tar.gz")
            if c is not None:
                corpora.append(c)
                with tarfile.open(c, "r:gz") as tf:
                    run["corpus"] = sum(1 for m in tf if m.isfile())
            f = find(d, "findings.tar.gz")
            if f is not None:
                findings.append(f)
                with tarfile.open(f, "r:gz") as tf:
                    run["findings"] = sum(1 for m in tf if m.isfile())
            if run["result"] != "PASS" or run["crashes"] or run["findings"]:
                row["ok"] = False
            row["runs"].append(run)
            row["executions"] += run["executions"]
            row["seconds"] += run["seconds"]
            row["crashes"] += max(run["crashes"], run["findings"])
        seeds = [r["seed"] for r in row["runs"] if r["seed"]]
        if len(seeds) != len(set(seeds)):
            row["ok"] = False
            out["notes"].append(f"{t}: both runs used the same seed")
        if not smoke and row["seconds"] < 28800:
            row["ok"] = False
            out["notes"].append(f"{t}: {row['seconds']} seconds of fuzzing, 28800 are required")
        row["merged_corpus"] = merge_tars(corpora, outdir / f"corpus-{t}.tar.gz") if corpora else 0
        row["merged_findings"] = merge_tars(findings, outdir / f"findings-{t}.tar.gz") if findings else 0
        out["ok"] = out["ok"] and row["ok"]
        out["targets"].append(row)
    out["executions"] = sum(r["executions"] for r in out["targets"])
    out["seconds"] = sum(r["seconds"] for r in out["targets"])
    out["crashes"] = sum(r["crashes"] for r in out["targets"])
    return out


def mutants(art, smoke):
    out = {"shards": [], "ok": True, "notes": [], "missed": [], "timeout": [], "unexplained": []}
    total = {k: 0 for k in OUTCOME_FILES}
    listed = set()
    tried = []
    for s in range(SHARDS):
        d = art / f"mutants-shard-{s}"
        row = {"shard": s, "result": "MISSING"}
        row.update({k: 0 for k in OUTCOME_FILES})
        mo = find(d, "outcomes.json")
        listed.update(lines_of(find(d, "mutants-list.txt")))
        if mo is not None:
            m = mo.parent
            for k in OUTCOME_FILES:
                ls = lines_of(m / f"{k}.txt")
                row[k] = len(ls)
                total[k] += len(ls)
                tried.extend(ls)
                if k in ("missed", "timeout"):
                    out[k].extend({"shard": s, "mutant": l} for l in ls)
            unexplained = lines_of(find(d, "mutants-missed-unexplained.txt"))
            out["unexplained"].extend(unexplained)
            row["unexplained"] = len(unexplained)
            # The rule of contrib/soundness/mutants.sh.
            ok = (find(d, "mutants-summary.txt") is not None and not unexplained
                  and row["timeout"] == 0 and row["caught"] > 0)
            row["result"] = "PASS" if ok else "FAIL"
        if row["result"] != "PASS":
            out["ok"] = False
        out["shards"].append(row)
    out["total"] = total
    out["tried"] = len(tried)
    out["listed"] = len(listed)
    if len(tried) != len(set(tried)):
        out["notes"].append("a mutant was tried in more than one shard")
    if not smoke:
        if not listed:
            out["ok"] = False
            out["notes"].append("the list of all mutants is missing")
        elif set(tried) != listed:
            out["ok"] = False
            out["notes"].append(
                f"the shards tried {len(set(tried))} different mutants, the full list has {len(listed)}: "
                f"{len(listed - set(tried))} not tried")
    # The exact change of every missed or timed-out mutant.
    diffs = {}
    for mj in art.glob("mutants-shard-*/**/mutants.json"):
        try:
            for m in json.loads(mj.read_text()):
                where = f"{m.get('file')}:{m['span']['start']['line']}:{m['span']['start']['column']}"
                diffs.setdefault(where, []).append(m.get("diff", ""))
        except (ValueError, KeyError, TypeError):
            pass
    for k in ("missed", "timeout"):
        for e in out[k]:
            m = re.match(r"^(\S+?:\d+:\d+): (.*)$", e["mutant"])
            if not m:
                continue
            want = "+++ " + m.group(2)
            e["diff"] = next((d for d in diffs.get(m.group(1), []) if want in d), "")
    return out


def cell(s):
    return str(s).replace("|", "\\|")


def render(kit, fz, mu, smoke, verdict):
    L = []
    add = L.append
    add("# Soundness kit, long runs")
    add("")
    if smoke:
        add("**Smoke run: a short trial of the jobs. This is not a result.**")
        add("")
    commit = os.environ.get("GITHUB_SHA", "")
    if commit:
        add(f"Commit `{commit}`, branch `{os.environ.get('GITHUB_REF_NAME', '')}`.")
    if os.environ.get("RUN_URL"):
        add(f"Run: {os.environ['RUN_URL']}")
    add("")
    add(f"**Overall: {verdict}**")
    add("")
    if "not run here" in verdict:
        add("Rows below for a part that was not run say FAIL or MISSING only because this run holds no results "
            "for it. Its results are those of the last run that included it.")
        add("")
    add("| part | result | in short |")
    add("|---|---|---|")
    b = kit["block"]
    kit_short = kit.get("totals_line", "") or "; ".join(kit["notes"])
    add(f"| full kit (fuzz and mutants rows left to the jobs below) | {'PASS' if kit['ok'] else 'FAIL'} | {cell(kit_short)} |")
    if b:
        block_result = "PASS" if str(b.get("verify", "")).startswith("Ok") else "FAIL"
        add(f"| proof of a full block, {cell(b.get('batch', ''))} signatures | {block_result} "
            f"| verify: {b.get('verify')}, peak memory {b.get('peak_memory_gb')} GB; {cell(b.get('times', ''))} |")
    add(f"| fuzzing | {'PASS' if fz['ok'] else 'FAIL'} | {fz['executions']} executions in {fz['seconds']} s "
        f"({fz['seconds'] / 3600:.1f} h) over {len(TARGETS)} targets, {fz['crashes']} crashes or findings |")
    t = mu["total"]
    add(f"| cargo-mutants | {'PASS' if mu['ok'] else 'FAIL'} | caught {t['caught']}, missed {t['missed']} "
        f"(not explained: {len(mu['unexplained'])}), timed out {t['timeout']}, did not build {t['unviable']}; "
        f"{mu['tried']} tried of {mu['listed']} |")
    add("")
    add("Results of the jobs as GitHub reports them: "
        + ", ".join(f"{k} {os.environ.get(v, '?')}" for k, v in
                    (("full-kit", "RESULT_FULL_KIT"), ("fuzz", "RESULT_FUZZ"), ("mutants", "RESULT_MUTANTS"))) + ".")
    add("")

    add("## Full kit")
    add("")
    if kit["present"]:
        add("```")
        for l in kit.get("header", []):
            add(l)
        add("```")
        add("")
        add("| step | result | seconds | what | detail |")
        add("|---|---|---|---|---|")
        for r in kit["rows"]:
            add(f"| {cell(r['name'])} | {r['result']} | {r['seconds']} | {cell(r['what'])} | {cell(r['detail'])} |")
        add("")
        add(f"{kit.get('totals_line', '')}. {kit.get('result_line', '')}. The rows `fuzz` and `mutants` say SKIP "
            "here because the jobs below run them.")
        if kit["failed"]:
            add(f"\nFailed: {', '.join(kit['failed'])}.")
        if kit["skipped_unexpected"]:
            add(f"\nSkipped, and must not be: {', '.join(kit['skipped_unexpected'])}.")
        if b:
            add("")
            add(f"Full block: n={b.get('batch')}, verify: {b.get('verify')}, peak memory (VmHWM) "
                f"{b.get('peak_memory_gb')} GB; {b.get('times')}.")
    for n in kit["notes"]:
        add(f"\n{n}.")
    add("")

    add("## Fuzzing")
    add("")
    add("| target | run | seed | executions | seconds | crashes | new findings kept | corpus files | result |")
    add("|---|---|---|---|---|---|---|---|---|")
    for row in fz["targets"]:
        for r in row["runs"]:
            add(f"| {row['target']} | {r['run']} | {r['seed']} | {r['executions']} | {r['seconds']} | {r['crashes']} "
                f"| {r['findings']} | {r['corpus']} | {r['result']} |")
        add(f"| **{row['target']}** | both | | **{row['executions']}** | **{row['seconds']}** | **{row['crashes']}** "
            f"| {row['merged_findings']} | {row['merged_corpus']} (together) | **{'PASS' if row['ok'] else 'FAIL'}** |")
    add("")
    add("All runs start from the same honest proofs (artifact `fuzz-fixture`). The corpora and findings of both "
        "runs of a target are together in `corpus-<target>.tar.gz` and `findings-<target>.tar.gz` of the artifact "
        "`soundness-long-summary`.")
    for n in fz["notes"]:
        add(f"\n{n}.")
    add("")

    add("## cargo-mutants")
    add("")
    add("| shard | caught | missed | not explained | timed out | did not build | result |")
    add("|---|---|---|---|---|---|---|")
    for r in mu["shards"]:
        add(f"| {r['shard']} | {r['caught']} | {r['missed']} | {r.get('unexplained', 0)} | {r['timeout']} "
            f"| {r['unviable']} | {r['result']} |")
    add(f"| **all** | **{t['caught']}** | **{t['missed']}** | **{len(mu['unexplained'])}** | **{t['timeout']}** "
        f"| **{t['unviable']}** | **{'PASS' if mu['ok'] else 'FAIL'}** |")
    add("")
    add(f"{mu['tried']} mutants tried; the full list has {mu['listed']}. The rule is that of "
        "`contrib/soundness/mutants.sh`: no mutant timed out, and every missed one is explained in "
        "`contrib/soundness/mutants-accepted.txt`.")
    for n in mu["notes"]:
        add(f"\n{n}.")
    for k, title in (("missed", "Missed"), ("timeout", "Timed out")):
        if mu[k]:
            add("")
            add(f"### {title}")
            for e in mu[k]:
                add("")
                flag = " (not explained)" if k == "missed" and e["mutant"] in mu["unexplained"] else ""
                add(f"- shard {e['shard']}: `{e['mutant']}`{flag}")
                if e.get("diff"):
                    add("")
                    add("  ```diff")
                    for dl in e["diff"].splitlines():
                        add("  " + dl)
                    add("  ```")
    add("")
    add("A PASS means these checks found no hole. It does not prove there is none.")
    return "\n".join(L) + "\n"


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    art, outdir = Path(sys.argv[1]), Path(sys.argv[2])
    outdir.mkdir(parents=True, exist_ok=True)
    smoke = os.environ.get("SMOKE", "0") == "1"
    kit = full_kit(art, smoke)
    fz = fuzzing(art, outdir, smoke)
    mu = mutants(art, smoke)
    # A run can be asked to leave parts out (the workflow's "parts" input).
    parts = os.environ.get("PARTS", "all")
    left_out = {"all": [], "no-fuzz": ["fuzz"], "mutants": ["fuzz", "full-kit"]}.get(parts, [])
    ok = mu["ok"] and ("full-kit" in left_out or kit["ok"]) and ("fuzz" in left_out or fz["ok"])
    for part, name in (("full-kit", "RESULT_FULL_KIT"), ("fuzz", "RESULT_FUZZ"), ("mutants", "RESULT_MUTANTS")):
        if part not in left_out and os.environ.get(name, "success") != "success":
            ok = False
    verdict = "PASS" if ok else "FAIL"
    if left_out:
        verdict += f" for the parts that ran; not run here: {', '.join(left_out)}"
    if smoke:
        verdict += " (smoke run, not a result)"
    (outdir / "summary.md").write_text(render(kit, fz, mu, smoke, verdict))
    (outdir / "summary.json").write_text(json.dumps(
        {"verdict": verdict, "smoke": smoke, "commit": os.environ.get("GITHUB_SHA", ""),
         "full_kit": kit, "fuzzing": fz, "mutants": mu}, indent=1) + "\n")
    print((outdir / "summary.md").read_text())
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
