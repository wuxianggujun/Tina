"""Check asset CLI Unicode paths and Windows UTF-16 argument rejection without a GPU."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from check_assetc_texture_batch import expect, run_json, snapshot, write_png


def inspect_catalog(validator, root, count, *extra):
    report = run_json(validator, "--root", root, "--typed-payloads", "--list-entries",
                      "--load-assets", "--plan-loads", *extra)
    for key, value in {"entries": count, "loadedAssets": count,
                       "validated": True, "contentHash": True}.items():
        expect(report[key], value, f"Unicode catalog {key}")
    ids = {row["id"] for row in report["items"]}
    expect(len(ids), count, "unique catalog AssetIds")
    expect({row["id"] for row in report["loaded"]}, ids, "loaded AssetIds")
    expect({row["id"] for row in report["loadPlan"]}, ids, "planned AssetIds")
    return ids


def run_cook_check(assetc, validator, work):
    source = work / "原图 source 🗺"
    source.mkdir(parents=True)
    image = source / "英雄 atlas 🧭.png"
    unchanged = source / "背景 unchanged 🗺.png"
    baseline, state = work / "已发布 catalog 🧭", work / "导入 state 🗺.tmeta"
    candidate, candidate_state = work / "暂存 catalog 🗺", work / "暂存 state 🧭.tmeta"
    write_png(image, 8, 8, (45, 160, 210, 255))
    write_png(unchanged, 4, 4, (80, 110, 40, 255))
    unchanged_bytes = unchanged.read_bytes()

    def cook(root, import_state, expected_mode, *extra):
        report = run_json(assetc, "--out", root, "--source-root", source,
                          "--import-state", import_state, "--texture", image,
                          "--texture-filter", "point", "--texture-mips", "off",
                          "--texture-grid", "2x2", "--texture", unchanged,
                          "--texture-mips", "off", *extra)
        expect(report["cookMode"], expected_mode, "Unicode cook mode")
        expect(report["entries"], 6, "Unicode atlas entries")
        expect(report["dependencies"], 4, "Unicode atlas dependencies")
        recooked, cooked, reused = {
            "full-recook": (2, 6, 0),
            "incremental-recook": (1, 5, 1),
            "clean-reuse": (0, 0, 6),
        }[expected_mode]
        for field, value in {"unitsTotal": 2, "unitsRecooked": recooked,
                             "objectsCooked": cooked, "objectsReused": reused,
                             "importStateCommitted": recooked > 0}.items():
            expect(report[field], value, f"Unicode {expected_mode} {field}")
        expect(Path(report["out"]).resolve(),
               (candidate if extra else root).resolve(), "Unicode JSON output path")
        return report

    cook(baseline, state, "full-recook")
    published = snapshot(baseline, state)
    ids = inspect_catalog(validator, baseline, 6)
    cook(baseline, state, "clean-reuse")
    expect(snapshot(baseline, state), published, "Unicode clean reuse preserves baseline")

    write_png(image, 8, 8, (150, 65, 220, 255))
    source_bytes = image.read_bytes()
    cook(baseline, state, "incremental-recook", "--stage-out", candidate,
         "--stage-import-state", candidate_state)
    expect(snapshot(baseline, state), published, "Unicode staging preserves baseline")
    expect(inspect_catalog(validator, candidate, 6), ids, "Unicode staging preserves AssetIds")
    staged = snapshot(candidate, candidate_state)
    expect(staged[0][0] != published[0][0], True, "Unicode staged content changed")
    cook(candidate, candidate_state, "clean-reuse")
    expect(snapshot(candidate, candidate_state), staged, "Unicode candidate clean reuse")
    expect(image.read_bytes(), source_bytes, "Unicode source PNG bytes preserved")
    expect(unchanged.read_bytes(), unchanged_bytes, "Unicode unchanged PNG bytes preserved")


def run_validator_check(assetc, validator, work):
    # Prepare through ASCII arguments so an old narrow-argv validator can be
    # tested independently even when the Unicode import case fails first.
    ascii_root = work / "ascii"
    run_json(assetc, "--out", ascii_root)
    unicode_root = work / "校验目录 catalog 🧭"
    unicode_root.mkdir()
    package = "资源包 packed 🗺.pck"
    shutil.copyfile(ascii_root / "catalog.pck", unicode_root / package)
    inspect_catalog(validator, unicode_root, 2, "--package", package)
    error = run_json(validator, "--root", unicode_root, "--package", "缺失 🧭.pck", exit_code=1)
    expect(error["status"], "error", "Unicode missing package error")


def run_invalid_utf16_check(assetc, validator, work):
    for executable, option in ((assetc, "--out"), (validator, "--root")):
        for unit in ("\ud800", "\udc00"):
            command = [str(executable), option, str(work / ("invalid-" + unit))]
            result = subprocess.run(command, stdin=subprocess.DEVNULL, capture_output=True,
                                    timeout=30, check=False)
            evidence = (f"command={command!r}, exit={result.returncode}, "
                        f"stdout={result.stdout!r}, stderr={result.stderr!r}")
            expect(result.returncode, 2, f"invalid UTF-16 rejected before resource IO, {evidence}")
            expect(result.stdout, b"", f"invalid UTF-16 emits no resource report, {evidence}")
            expected = (f"{executable.stem} command-line argument 2 contains invalid UTF-16\n"
                        .encode("ascii"))
            expect(result.stderr.replace(b"\r\n", b"\n"), expected,
                   f"invalid UTF-16 diagnostic, {evidence}")
    expect(list(work.iterdir()), [], "invalid UTF-16 creates no files or directories")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assetc", type=Path, required=True)
    parser.add_argument("--validator", type=Path, required=True)
    parser.add_argument("--temporary-root", type=Path, help="existing parent for generated test files")
    args = parser.parse_args()
    failures = []
    generated_bytes = None
    removed = False
    try:
        assetc, validator = args.assetc.resolve(strict=True), args.validator.resolve(strict=True)
        with tempfile.TemporaryDirectory(prefix="tina-asset-cli-unicode-", dir=args.temporary_root) as directory:
            work = Path(directory)
            checks = [("Unicode import and staging", run_cook_check),
                      ("Unicode validator root and package", run_validator_check)]
            if os.name == "nt":
                checks.append(("invalid UTF-16", run_invalid_utf16_check))
            for index, (label, check) in enumerate(checks):
                case = work / f"case-{index}"
                case.mkdir()
                try:
                    check(assetc, validator, case)
                except (OSError, ValueError, KeyError, subprocess.TimeoutExpired) as error:
                    failures.append(f"{label} failed\n{error}")
            generated_bytes = sum(path.stat().st_size for path in work.rglob("*") if path.is_file())
        removed = not work.exists()
        expect(removed, True, "Unicode temporary directory removed")
    except (OSError, ValueError, KeyError, subprocess.TimeoutExpired) as error:
        failures.append(str(error))
    cleanup = (f"temporary files: {generated_bytes} -> 0 bytes" if removed else
               f"temporary cleanup unverified, measured bytes: {generated_bytes}")
    if failures:
        parser.exit(1, "asset CLI Unicode check failed\n" + "\n".join(failures) + f"\n{cleanup}\n")
    print("asset CLI Unicode check passed (import, clean reuse, staged recook, stable AssetIds, "
          "validator root/package, missing package"
          + (", four invalid UTF-16 arguments" if os.name == "nt" else "")
          + f"); {cleanup}")


if __name__ == "__main__":
    main()
