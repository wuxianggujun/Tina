"""Exercise incremental PNG batch imports and sprite grids with the SDK command-line tools."""

import argparse
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib


def expect(actual, expected, label):
    if actual != expected:
        raise ValueError(f"{label}: expected {expected!r}, got {actual!r}")


def run_json(executable, *args, exit_code=0, timeout=30):
    """Require one UTF-8 JSON object and retain raw process evidence on failure."""
    command = [str(executable), *map(str, args)]

    def failure(reason, actual_exit, stdout, stderr):
        # repr(bytes) preserves empty output, BOMs, invalid UTF-8 and control bytes.
        # Keep the streams separate so an error cannot look like valid JSON stdout.
        return ValueError(
            f"{Path(executable).name}: {reason}\n"
            f"command = {json.dumps(command, ensure_ascii=True)}\n"
            f"exit code = {actual_exit}, expected = {exit_code}\n"
            f"stdout ({len(stdout)} bytes) = {stdout!r}\n"
            f"stderr ({len(stderr)} bytes) = {stderr!r}"
        )

    try:
        result = subprocess.run(
            command,
            stdin=subprocess.DEVNULL,
            capture_output=True,
            timeout=timeout,
            check=False,
        )
    except subprocess.TimeoutExpired as error:
        raise failure(f"timed out after {error.timeout} seconds", "unavailable (timeout)",
                      error.stdout or b"", error.stderr or b"") from error
    except OSError as error:
        raise failure(f"could not start process ({error})", "unavailable (not started)",
                      b"", b"") from error

    if result.returncode != exit_code:
        raise failure("unexpected process exit", result.returncode, result.stdout, result.stderr)
    try:
        report = json.loads(result.stdout.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as error:
        raise failure(f"invalid UTF-8 JSON report ({error})", result.returncode,
                      result.stdout, result.stderr) from error
    if not isinstance(report, dict):
        raise failure(f"JSON report must be an object, got {type(report).__name__}",
                      result.returncode, result.stdout, result.stderr)
    expected_status = "error" if exit_code else "ok"
    if report.get("status") != expected_status:
        raise failure(f"JSON status expected {expected_status!r}, got {report.get('status')!r}",
                      result.returncode, result.stdout, result.stderr)
    return report


def write_png(path, width, height, pixel):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    rows = (b"\0" + bytes(pixel) * width) * height
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
                     + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def payload_size(width, height, *, mips, bc3=False):
    # Texture2DPayload.hpp: v2 header, one descriptor per level, then pixel data.
    total = 32
    while True:
        total += 8
        total += (((width + 3) // 4) * ((height + 3) // 4) * 16 if bc3 else width * height * 4)
        if not mips or (width, height) == (1, 1):
            return total
        width, height = max(width // 2, 1), max(height // 2, 1)


def texture_sizes(validator, root, count=2):
    report = run_json(validator, "--root", root, "--typed-payloads", "--list-entries", "--load-assets")
    expect(report["validated"], True, "catalog validated")
    expect(report["contentHash"], True, "catalog content verified")
    expect(report["entries"], count, "catalog entries")
    expect(report["loadedAssets"], count, "loaded textures")
    items, loaded = report["items"], report["loaded"]
    expect([row["kind"] for row in loaded], [1] * count, "loaded asset kinds (Texture2D)")
    sizes = {row["id"]: row["payloadBytes"] for row in loaded}
    expect(len(sizes), count, "distinct AssetIds")
    expect(set(sizes), {row["id"] for row in items}, "loaded and catalog AssetIds")
    return sizes


def snapshot(root, import_state):
    files = (root / "catalog.pck", import_state)
    return [(path.read_bytes(), path.stat().st_mtime_ns) for path in files]


def run_check(assetc, validator, work):
    source, baseline, candidate = (work / name for name in ("source", "baseline", "candidate"))
    source.mkdir()
    terrain, pixels = source / "terrain.png", source / "pixels.png"
    state, candidate_state = work / "baseline.tmeta", work / "candidate.tmeta"
    write_png(terrain, 16, 8, (80, 230, 120, 255))
    write_png(pixels, 8, 8, (200, 150, 230, 184))

    def cook_args(root, import_state, compression, include_pixels=True):
        pixels_options = ("--texture", pixels, "--texture-filter", "point", "--texture-mips", "off")
        return (
            "--out", root, "--source-root", source, "--import-state", import_state,
            "--texture", terrain, "--texture-filter", "anisotropic", "--texture-wrap", "repeat",
            "--texture-compression", compression,
            *(pixels_options if include_pixels else ()),
        )

    def cook(root, import_state, compression, mode, recooked, reused, *extra,
             include_pixels=True, removed=0):
        report = run_json(assetc, *cook_args(root, import_state, compression, include_pixels), *extra)
        for field, expected in {
            "cookMode": mode,
            "unitsTotal": 2 if include_pixels else 1,
            "unitsRecooked": recooked,
            "unitsRemoved": removed,
            "objectsCooked": recooked,
            "objectsReused": reused,
            "importStateCommitted": recooked > 0 or removed > 0,
        }.items():
            expect(report[field], expected, f"{mode}: {field}")

    cook(baseline, state, "bc3", "full-recook", 2, 0)
    baseline_snapshot = snapshot(baseline, state)
    sizes = texture_sizes(validator, baseline)
    terrain_bc3 = payload_size(16, 8, mips=True, bc3=True)
    pixels_rgba8 = payload_size(8, 8, mips=False)
    expect(sorted(sizes.values()), sorted((terrain_bc3, pixels_rgba8)), "baseline payload sizes")
    terrain_id = next(asset_id for asset_id, size in sizes.items() if size == terrain_bc3)

    cook(baseline, state, "bc3", "clean-reuse", 0, 2)
    expect(snapshot(baseline, state) == baseline_snapshot, True, "clean reuse leaves baseline unchanged")

    stage_args = ("--stage-out", candidate, "--stage-import-state", candidate_state)
    original_pixels = pixels.read_bytes()
    pixels.write_bytes(b"not a PNG")
    error = run_json(assetc, *cook_args(baseline, state, "rgba8"), *stage_args, exit_code=1)
    # ErrorDomain::Asset and Asset::InvalidCatalogConfig.
    expect((error["domain"], error["code"]), (6, 13), "corrupt PNG error code")
    expect("not a decodable Texture2D source" in error["message"], True, "corrupt PNG decode error")
    expect(snapshot(baseline, state) == baseline_snapshot, True, "failed staging leaves baseline unchanged")
    expect((candidate / "catalog.pck").exists(), False, "failed staging leaves no candidate catalog")
    expect(candidate_state.exists(), False, "failed staging leaves no candidate import state")

    pixels.write_bytes(original_pixels)
    cook(baseline, state, "rgba8", "incremental-recook", 1, 1, *stage_args)
    expect(snapshot(baseline, state) == baseline_snapshot, True, "incremental staging leaves baseline unchanged")
    sizes[terrain_id] = payload_size(16, 8, mips=True)
    expect(texture_sizes(validator, candidate), sizes, "stable AssetIds and only terrain payload size changes")

    candidate_snapshot = snapshot(candidate, candidate_state)
    cook(candidate, candidate_state, "rgba8", "clean-reuse", 0, 2)
    expect(snapshot(candidate, candidate_state) == candidate_snapshot, True, "candidate package and state are reusable")

    reduced, reduced_state = work / "reduced", work / "reduced.tmeta"
    cook(candidate, candidate_state, "rgba8", "incremental-recook", 0, 1,
         "--stage-out", reduced, "--stage-import-state", reduced_state,
         include_pixels=False, removed=1)
    expect(snapshot(candidate, candidate_state) == candidate_snapshot, True,
           "staged removal leaves the candidate package and state unchanged")
    expect(texture_sizes(validator, reduced, count=1), {terrain_id: sizes[terrain_id]},
           "reduced catalog contains only the original terrain AssetId and payload size")

    reduced_snapshot = snapshot(reduced, reduced_state)
    cook(reduced, reduced_state, "rgba8", "clean-reuse", 0, 1, include_pixels=False)
    expect(snapshot(reduced, reduced_state) == reduced_snapshot, True,
           "clean reuse leaves the reduced package and state unchanged")


def run_atlas_check(assetc, validator, work):
    source, baseline, candidate = (work / name for name in ("source", "baseline", "candidate"))
    source.mkdir(parents=True)
    atlas, standalone = source / "atlas.png", source / "standalone.png"
    state, candidate_state = work / "baseline.tmeta", work / "candidate.tmeta"
    write_png(atlas, 8, 8, (140, 100, 210, 255))
    write_png(standalone, 4, 4, (20, 100, 180, 255))

    def cook(root, import_state, grid, mode, recooked, cooked, reused, sprites, *extra):
        report = run_json(
            assetc, "--out", root, "--source-root", source, "--import-state", import_state,
            "--texture", atlas, "--texture-filter", "point", "--texture-wrap", "clamp",
            "--texture-mips", "off", "--texture-grid", grid,
            "--texture", standalone, "--texture-mips", "off", *extra,
        )
        for field, expected in {
            "cookMode": mode,
            "unitsTotal": 2,
            "unitsRecooked": recooked,
            "unitsRemoved": 0,
            "objectsCooked": cooked,
            "objectsReused": reused,
            "entries": 2 + sprites,
            "dependencies": sprites,
            "importStateCommitted": recooked > 0,
        }.items():
            expect(report[field], expected, f"atlas {grid} {mode}: {field}")

    def inspect_atlas(root, sprites):
        report = run_json(validator, "--root", root, "--typed-payloads", "--list-entries", "--load-assets")
        expect(report["validated"], True, "atlas catalog validated")
        expect(report["contentHash"], True, "atlas catalog content verified")
        expect(report["entries"], 2 + sprites, "atlas catalog entries")
        expect(report["dependencies"], sprites, "atlas catalog dependencies")
        expect(report["loadedAssets"], 2 + sprites, "atlas loaded assets")
        items = {row["id"]: (row["kind"], row["dependencyCount"]) for row in report["items"]}
        loaded = {row["id"]: row for row in report["loaded"]}
        expect(len(items), 2 + sprites, "distinct atlas AssetIds")
        expect({asset_id: row["kind"] for asset_id, row in loaded.items()},
               {asset_id: kind for asset_id, (kind, _) in items.items()}, "loaded atlas AssetIds and kinds")
        expect(sorted(items.values()), [(1, 0)] * 2 + [(4, 1)] * sprites,
               "two textures and one texture dependency per Sprite")
        textures = {asset_id: row["payloadBytes"] for asset_id, row in loaded.items() if row["kind"] == 1}
        expect(sorted(textures.values()), sorted((payload_size(8, 8, mips=False), payload_size(4, 4, mips=False))),
               "atlas and standalone texture payload sizes")
        return textures, {asset_id for asset_id, (kind, _) in items.items() if kind == 4}

    cook(baseline, state, "2x2", "full-recook", 2, 6, 0, 4)
    original = snapshot(baseline, state)
    original_textures, original_sprites = inspect_atlas(baseline, 4)

    cook(baseline, state, "1x2", "incremental-recook", 1, 3, 1, 2,
         "--stage-out", candidate, "--stage-import-state", candidate_state)
    expect(snapshot(baseline, state), original, "atlas staging leaves the baseline unchanged")
    current_textures, current_sprites = inspect_atlas(candidate, 2)
    expect(current_textures, original_textures, "reslicing preserves both texture AssetIds and payload sizes")
    expect(current_sprites <= original_sprites, True, "reslicing retains two Sprite AssetIds without replacements")
    expect(len(original_sprites - current_sprites), 2, "reslicing removes two old Sprite AssetIds")

    staged = snapshot(candidate, candidate_state)
    cook(candidate, candidate_state, "1x2", "clean-reuse", 0, 0, 4, 2)
    expect(snapshot(candidate, candidate_state), staged, "clean reuse leaves the staged atlas unchanged")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assetc", type=Path, required=True, help="path to tina_assetc")
    parser.add_argument("--validator", type=Path, required=True, help="path to tina_catalog_validate")
    args = parser.parse_args()
    try:
        with tempfile.TemporaryDirectory(prefix="tina-assetc-texture-batch-") as directory:
            work = Path(directory)
            assetc, validator = args.assetc.resolve(strict=True), args.validator.resolve(strict=True)
            run_check(assetc, validator, work)
            run_atlas_check(assetc, validator, work / "atlas")
            generated_bytes = sum(path.stat().st_size for path in work.rglob("*") if path.is_file())
        expect(work.exists(), False, "temporary directory removed")
    except (OSError, ValueError, KeyError, subprocess.TimeoutExpired) as error:
        parser.exit(1, f"assetc texture batch check failed: {error}\n")
    print("assetc texture batch check passed (full, clean, failed staging, retry, staged removal, reduced clean,"
          " staged atlas reslice, atlas clean reuse)"
          f"; temporary files: {generated_bytes} -> 0 bytes")


if __name__ == "__main__":
    main()
