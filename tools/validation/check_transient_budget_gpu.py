"""Verify same-frame transient geometry retries against an installed Tina SDK."""

import argparse
import hashlib
import json
from pathlib import Path

from check_bc_texture_gpu import launch, read_ppm, report_identity


FIXTURES = ("ui-vertex", "ui-index", "sprite-vertex", "sprite-index")
FRAMES = 12
TOLERANCE = 1


def validate_report(report, api, fixture, build_id, configuration):
    identity = report_identity(report, api)
    if identity != {"sdkVersion": "0.6.0", "sdkBuildId": build_id, "sdkConfiguration": configuration}:
        raise ValueError("unexpected installed SDK identity")
    if fixture not in FIXTURES:
        raise ValueError("unknown fixture")
    sprite = fixture.startswith("sprite-")
    vertex_limit, index_limit = (416, 128) if fixture.endswith("-vertex") else (1024, 48)
    # Two quads fit exactly on one axis. An additional UI quad costs 4 * 52
    # vertex bytes and six U32 indices. The sprite needs 16 bytes of padding
    # before the UI vertex stream, so both scene variants have the same total.
    expected = {
        "status": "ok", "fixture": fixture, "frames": FRAMES, "rejected": 2 * FRAMES,
        "submitted": FRAMES, "presented": FRAMES, "skipped": 0, "lastCheckedFrameIndex": FRAMES - 1,
        "requestedVertexBytes": 416, "requestedIndexBytes": 48,
        "peakRequestedVertexBytes": 624, "peakRequestedIndexBytes": 72,
        "vertexLimitBytes": vertex_limit, "indexLimitBytes": index_limit,
        "vertexReservationBytes": vertex_limit, "indexReservationBytes": index_limit,
        "rejectedByLimit": 2 * FRAMES, "rejectedByBackend": 0,
        "postProcessChains": FRAMES, "postProcessPasses": FRAMES * 4,
        "spriteDraws": FRAMES if sprite else 0, "pins": FRAMES if sprite else 0,
        "releasedPins": FRAMES if sprite else 0, "completedTextures": 1 if sprite else 0,
        "destroyedTargets": 2, "cleanupOk": True, "liveResourcesAfterShutdown": 0,
        "liveRenderTexturesAfterShutdown": 0, "pendingRetirementsAfterShutdown": 0,
        "shutdownResourceImbalances": 0,
    }
    for key, value in expected.items():
        actual = report.get(key)
        if type(actual) is not type(value) or actual != value:
            raise ValueError(f"{fixture} {key} expected {value!r}, got {actual!r}")
    for key, minimum in (("width", 112), ("height", 64)):
        if type(report.get(key)) is not int or not minimum <= report[key] <= 4096:
            raise ValueError(f"invalid framebuffer {key}")
    return identity


def compare_capture(report, ppm):
    width, height, data = read_ppm(ppm)
    if (width, height) != (report["width"], report["height"]):
        raise ValueError("capture extent differs from report")
    maximum = 0
    for y in range(height):
        for x in range(width):
            # Check the entire background, including the rejected magenta quad.
            expected = (0, 0, 0)
            if 8 <= y < 32:
                if 8 <= x < 32:
                    expected = (0, 255, 0)
                elif 80 <= x < 104:
                    expected = (0, 0, 255)
            offset = (y * width + x) * 3
            actual = tuple(data[offset:offset + 3])
            error = max(abs(a - b) for a, b in zip(actual, expected))
            if error > TOLERANCE:
                raise ValueError(f"pixel ({x},{y}) expected {expected}, got {actual}")
            maximum = max(maximum, error)
    return {"pixelsChecked": width * height, "maximumError": maximum}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--probe", required=True, type=Path)
    parser.add_argument("--api", required=True, choices=("d3d11", "d3d12"))
    parser.add_argument("--configuration", required=True, choices=("Debug", "Release"))
    parser.add_argument("--expected-build-id", required=True)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    summary = {"status": "failed", "api": args.api, "configuration": args.configuration,
               "expectedBuildId": args.expected_build_id, "tolerance": TOLERANCE, "cases": []}
    try:
        probe = args.probe.resolve(strict=True)
        fingerprint = hashlib.sha256(probe.read_bytes()).hexdigest()
        summary["probeSha256"] = fingerprint
        for fixture in FIXTURES:
            case = {"fixture": fixture, "status": "failed"}
            summary["cases"].append(case)
            ppm = (args.output / f"{fixture}.ppm").resolve()
            report = launch([probe, args.api, fixture, ppm], args.output / f"{fixture}-process.json")
            case["report"] = report
            summary["sdk"] = validate_report(report, args.api, fixture, args.expected_build_id, args.configuration)
            case.update(compare_capture(report, ppm), status="passed")
        if hashlib.sha256(probe.read_bytes()).hexdigest() != fingerprint:
            raise ValueError("probe changed during the matrix")
        summary["status"] = "passed"
    except (OSError, ValueError, KeyError, TypeError, OverflowError) as error:
        summary["error"] = str(error)
    (args.output / "summary.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(json.dumps({key: value for key, value in summary.items() if key != "cases"}, indent=2))
    return 0 if summary["status"] == "passed" else 1


if __name__ == "__main__":
    raise SystemExit(main())
