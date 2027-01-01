"""Check installed-SDK Retained UI and Sprite2D direct-presentation colors."""

import argparse
import hashlib
import json
import math
from pathlib import Path

from check_bc_texture_gpu import launch, read_ppm, report_identity

ROW_NAMES = ("SpriteLinear", "ImageLinear", "Solid", "ImageSrgb", "SpriteSrgb")
ROW_TOPS = (16, 48, 80, 112, 144)
LEFT, SWATCH_WIDTH, ROW_HEIGHT = 8, 2, 16


def source_pixels():
    pixels = [(i, 255 - i, i ^ 128, 255) for i in range(256)]
    for rgb in ((21, 20, 39), (54, 199, 188)):
        pixels.extend((*rgb, alpha) for alpha in (0, 1, 32, 64, 127, 128, 192, 254, 255))
    return pixels


def over_white(pixel, decode):
    alpha = pixel[3] / 255.0
    values = []
    for channel in pixel[:3]:
        c = channel / 255.0
        if decode:
            c = c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4
        values.append(math.floor((c * alpha + 1 - alpha) * 255 + 0.5))
    return tuple(values)


def validate_report(report, api, build_id):
    identity = report_identity(report, api)
    if identity["sdkBuildId"] != build_id:
        raise ValueError("unexpected installed SDK build ID")
    if (report.get("frames") != 24 or report.get("retired") != 2 or
            report.get("layoutsMatched") is not True or report.get("resolverCalls", 0) <= 0 or
            report.get("releasedPins", 0) <= 0 or report.get("swatches") != len(source_pixels())):
        raise ValueError("incomplete retained UI, frame pin or retirement evidence")
    for name in ("width", "height", "logicalWidth", "logicalHeight"):
        value = report.get(name)
        if type(value) is not int or not 0 < value <= 16384:
            raise ValueError("invalid window extent")
    if (report["logicalWidth"] < LEFT + SWATCH_WIDTH * len(source_pixels()) + 8 or
            report["logicalHeight"] < ROW_TOPS[-1] + ROW_HEIGHT + 8):
        raise ValueError("swatches are outside the window")
    return identity


def compare_capture(report, ppm_path):
    width, height, data = read_ppm(ppm_path)
    if (width, height) != (report["width"], report["height"]):
        raise ValueError("capture extent differs from report")
    sx, sy = width / report["logicalWidth"], height / report["logicalHeight"]
    if sx < 1 or sy < 1:
        raise ValueError("capture does not resolve the individual swatches")
    if tuple(data[:3]) != (255, 255, 255):
        raise ValueError("white background pixel mismatch")
    pixels = source_pixels()
    rows = []
    for row, (name, top) in enumerate(zip(ROW_NAMES, ROW_TOPS)):
        decoded = row >= 3
        checked = maximum = 0
        coverage = [0] * len(pixels)
        alpha_counts = {"opaque": 0, "transparent": 0, "translucent": 0}
        samples = {}
        # Check interior rows and omit only a narrow guard around swatch edges.
        # Physical positions are derived from the actual committed window metrics.
        for y in range(math.ceil((top + 4) * sy), math.floor((top + ROW_HEIGHT - 4) * sy)):
            for x in range(math.ceil(LEFT * sx), math.floor((LEFT + len(pixels) * SWATCH_WIDTH) * sx)):
                u = ((x + 0.5) / sx - LEFT) / SWATCH_WIDTH
                if min(u % 1, 1 - u % 1) * SWATCH_WIDTH * sx < 0.2:
                    continue
                index = math.floor(u)
                if not 0 <= index < len(pixels):
                    continue
                pixel = pixels[index]
                expected = over_white(pixel, decoded)
                offset = (y * width + x) * 3
                actual = tuple(data[offset:offset + 3])
                error = max(abs(a - b) for a, b in zip(actual, expected))
                tolerance = 1 if decoded or pixel[3] != 255 else 0
                if error > tolerance:
                    raise ValueError(f"{name} pixel ({x},{y}), swatch {index}: {actual} != {expected}, error {error}")
                maximum = max(maximum, error)
                checked += 1
                coverage[index] += 1
                alpha_counts["opaque" if pixel[3] == 255 else "transparent" if pixel[3] == 0 else "translucent"] += 1
                if index in (264, 270, 273):
                    samples[str(index)] = {"source": pixel, "actual": actual, "expected": expected}
        if not all(coverage) or not all(alpha_counts.values()):
            raise ValueError(f"{name} is missing swatch or alpha coverage")
        rows.append({"name": name, "pixelsChecked": checked, "maximumError": maximum,
                     "swatchesChecked": len(coverage), "alphaPixelsChecked": alpha_counts, "samples": samples})
    return {"rows": rows, "pixelsChecked": sum(row["pixelsChecked"] for row in rows)}


def argument_parser():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--probe", required=True, type=Path)
    parser.add_argument("--api", required=True, choices=("d3d11", "d3d12"))
    parser.add_argument("--expected-build-id", required=True)
    parser.add_argument("--output", required=True, type=Path)
    return parser


def main():
    args = argument_parser().parse_args()
    # Refuse existing evidence directories and never replace a prior failure.
    args.output.mkdir(parents=True, exist_ok=False)
    result = {"status": "failed", "api": args.api}
    try:
        probe = args.probe.resolve(strict=True)
        before = hashlib.sha256(probe.read_bytes()).hexdigest()
        ppm = (args.output / "capture.ppm").resolve()
        report = launch([probe, args.api, ppm], args.output / "process.json")
        identity = validate_report(report, args.api, args.expected_build_id)
        if hashlib.sha256(probe.read_bytes()).hexdigest() != before:
            raise ValueError("probe changed during verification")
        result.update(compare_capture(report, ppm))
        result.update(status="passed", sdk=identity, probeSha256=before, report=report)
    except (OSError, ValueError, KeyError, TypeError, OverflowError) as error:
        result["error"] = str(error)
    (args.output / "summary.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(json.dumps(result, indent=2))
    return 0 if result["status"] == "passed" else 1


if __name__ == "__main__":
    raise SystemExit(main())
