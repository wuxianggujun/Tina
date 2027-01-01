"""Verify opaque BC1 imports, incremental settings, and failed alpha staging through the CLI."""

import argparse
from pathlib import Path
import subprocess
import tempfile

from check_assetc_texture_batch import expect, run_json, snapshot, texture_sizes, write_png


def run_check(assetc, validator, work, consumer=None):
    source = work / "source"
    source.mkdir()
    image = source / "terrain.png"
    overlay = source / "overlay.png"
    write_png(image, 5, 3, (247, 0, 85, 255))
    write_png(overlay, 2, 2, (100, 220, 160, 128))
    if consumer is not None:
        result = subprocess.run([consumer, source, image], stdin=subprocess.DEVNULL,
                                capture_output=True, encoding="utf-8", errors="replace", timeout=30, check=False)
        expect(result.returncode, 0, f"installed consumer exit ({result.stdout}{result.stderr})")
        expect(result.stdout.strip(), "BC1 installed consumer passed", "installed consumer output")
    original_png = image.read_bytes()
    baseline, state = work / "baseline", work / "baseline.tmeta"

    def options(root, import_state, compression="bc1", mips="on"):
        return (
            "--out", root, "--source-root", source, "--import-state", import_state,
            "--texture", image, "--texture-filter", "anisotropic", "--texture-wrap", "repeat",
            "--texture-compression", compression, "--texture-mips", mips,
            "--texture", overlay, "--texture-filter", "point", "--texture-mips", "off",
        )

    def cook(root, import_state, compression="bc1", mips="on", *, mode, recooked, reused, extra=()):
        report = run_json(assetc, *options(root, import_state, compression, mips), *extra)
        for field, value in {
            "cookMode": mode, "unitsTotal": 2, "unitsRecooked": recooked,
            "objectsCooked": recooked, "objectsReused": reused,
            "importStateCommitted": recooked > 0,
        }.items():
            expect(report[field], value, f"{mode}: {field}")

    cook(baseline, state, mode="full-recook", recooked=2, reused=0)
    sizes = texture_sizes(validator, baseline)
    texture_id = next(asset_id for asset_id, size in sizes.items() if size == 88)
    # 32-byte v2 header + 3*8-byte descriptors + (2+1+1)*8 BC1 block bytes.
    expect(sizes[texture_id], 88, "5x3 BC1 mip payload")
    original = snapshot(baseline, state)
    cook(baseline, state, mode="clean-reuse", recooked=0, reused=2)
    expect(snapshot(baseline, state), original, "clean reuse keeps baseline and state")

    bc3, bc3_state = work / "bc3", work / "bc3.tmeta"
    cook(baseline, state, compression="bc3", mode="incremental-recook", recooked=1, reused=1,
         extra=("--stage-out", bc3, "--stage-import-state", bc3_state))
    sizes[texture_id] = 120
    expect(texture_sizes(validator, bc3), sizes, "BC3 keeps identity with 16-byte blocks and reuses RGBA8")
    expect(snapshot(baseline, state), original, "format staging preserves BC1 baseline")

    candidate, candidate_state = work / "candidate", work / "candidate.tmeta"
    stage = ("--stage-out", candidate, "--stage-import-state", candidate_state)
    write_png(image, 5, 3, (247, 0, 85, 254))
    failure = run_json(assetc, *options(baseline, state, mips="off"), *stage, exit_code=1)
    expect((failure["domain"], failure["code"]), (6, 13), "nonopaque BC1 error")
    expect("fully opaque" in failure["message"], True, "actionable alpha error")
    expect(snapshot(baseline, state), original, "failed alpha staging preserves baseline and state")
    expect((candidate / "catalog.pck").exists(), False, "failure publishes no candidate package")
    expect(candidate_state.exists(), False, "failure publishes no candidate state")

    image.write_bytes(original_png)
    cook(baseline, state, mips="off", mode="incremental-recook", recooked=1, reused=1, extra=stage)
    # 32-byte header + one descriptor + two 8-byte blocks for the base image.
    sizes[texture_id] = 56
    expect(texture_sizes(validator, candidate), sizes, "opaque retry keeps identity and reuses RGBA8")
    expect(snapshot(baseline, state), original, "retry keeps live baseline unchanged")
    current = snapshot(candidate, candidate_state)
    cook(candidate, candidate_state, mips="off", mode="clean-reuse", recooked=0, reused=2)
    expect(snapshot(candidate, candidate_state), current, "BC1 retry output is reusable")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assetc", type=Path, required=True)
    parser.add_argument("--validator", type=Path, required=True)
    parser.add_argument("--temp-root", type=Path)
    parser.add_argument("--consumer", type=Path, help="optional installed public API probe")
    args = parser.parse_args()
    try:
        with tempfile.TemporaryDirectory(prefix="tina-bc1-import-", dir=args.temp_root) as directory:
            work = Path(directory)
            consumer = args.consumer.resolve(strict=True) if args.consumer else None
            run_check(args.assetc.resolve(strict=True), args.validator.resolve(strict=True), work, consumer)
            generated_bytes = sum(path.stat().st_size for path in work.rglob("*") if path.is_file())
        expect(work.exists(), False, "temporary directory removed")
    except (OSError, ValueError, KeyError, subprocess.TimeoutExpired) as error:
        parser.exit(1, f"assetc BC1 import check failed: {error}\n")
    print("assetc BC1 import check passed (opaque PNG, mip sizes, clean reuse, format staging,"
          " alpha rejection, opaque retry, retry clean reuse)"
          f"; temporary files: {generated_bytes} -> 0 bytes")


if __name__ == "__main__":
    main()
