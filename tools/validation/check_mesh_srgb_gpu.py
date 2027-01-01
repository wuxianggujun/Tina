"""Check installed-SDK static/skinned Mesh3D sRGB sampling and presentation."""

import argparse
import hashlib
import json
import math
from pathlib import Path

from check_bc_texture_gpu import launch, read_ppm, report_identity

SWATCHES, ROWS = 24, 16
LEFT, TOP, CELL_WIDTH, ROW_STEP, QUAD_WIDTH, QUAD_HEIGHT = 16, 16, 24, 20, 20, 12
REFERENCE_TOLERANCE, PAIR_TOLERANCE = 1, 2


def source_pixels():
    pixels = [(c, c, c, 255) for c in (0, 1, 9, 10, 11, 12, 21, 54, 128, 199, 254, 255)]
    for rgb in ((21, 20, 39), (54, 199, 188)):
        pixels.extend((*rgb, alpha) for alpha in (0, 1, 64, 128, 192, 254))
    return pixels


def decode(channel):
    value = channel / 255.0
    return value / 12.92 if value <= 0.04045 else ((value + 0.055) / 1.055) ** 2.4


def encode(value):
    return value * 12.92 if value <= 0.0031308 else 1.055 * value ** (1 / 2.4) - 0.055


def expected_color(pixel, blend, hdr):
    # No direct lights or IBL. Metallic=0 gives F0=.04. Ambient=.5 adds .005
    # specular and .5*albedo. Emissive rows use black albedo and .5*emissive.
    alpha = pixel[3] / 255.0 if blend else 1.0
    result = []
    for channel in pixel[:3]:
        linear = decode(channel) * 0.5 + 0.005
        output = encode(linear * alpha + 1 - alpha) if hdr else encode(linear) * alpha + 1 - alpha
        result.append(min(255, max(0, math.floor(output * 255 + 0.5))))
    return tuple(result)


def row_name(row):
    return "/".join(("Emissive" if row >= 8 else "BaseColor",
                     "Skinned" if (row // 4) % 2 else "Static",
                     "Blend" if (row // 2) % 2 else "Opaque",
                     "LinearControl" if row % 2 else "Srgb"))


def validate_report(report, api, path, build_id):
    identity = report_identity(report, api)
    if identity != {"sdkVersion": "0.6.0", "sdkBuildId": build_id, "sdkConfiguration": "Release"}:
        raise ValueError("unexpected installed Release SDK identity")
    expected = {"path": path, "frames": 24, "swatches": SWATCHES, "rows": ROWS,
                "logicalWidth": 640, "logicalHeight": 360, "retiredTextures": 2, "completedTextures": 2,
                "retiredMeshes": SWATCHES * 2, "completedMeshes": SWATCHES * 2,
                "clearedMaterials": SWATCHES * 8, "uploadedTextureLevels": 2,
                "staticItems": SWATCHES * 8, "skinnedItems": SWATCHES * 8,
                "staticVisible": SWATCHES * 8, "skinnedVisible": SWATCHES * 8, "staticOnly": False,
                "liveRenderTextures": 0}
    if any(report.get(key) != value for key, value in expected.items()):
        raise ValueError("incomplete Mesh3D, capture or retirement evidence")
    if report.get("pins", 0) <= 0 or report["pins"] != report.get("releasedPins"):
        raise ValueError("frame pins were not fully released")
    if report.get("submitted", 0) < 20 or report.get("presented") != report["submitted"]:
        raise ValueError("missing submitted/presented frames")
    if path == "hdr":
        if (report.get("postProcessChains") != report["submitted"] or
                report.get("postProcessPasses", 0) < report["postProcessChains"] or
                report.get("peakLiveRenderTextures", 0) < 2):
            raise ValueError("HDR chain or intermediate targets were not exercised")
    elif path != "direct" or any(report.get(key) != 0 for key in ("postProcessChains", "postProcessPasses", "peakLiveRenderTextures")):
        raise ValueError("direct path unexpectedly used post processing")
    for name in ("width", "height"):
        if type(report.get(name)) is not int or not 0 < report[name] <= 16384:
            raise ValueError("invalid framebuffer extent")
    return identity


def compare_capture(report, ppm):
    width, height, data = read_ppm(ppm)
    if (width, height) != (report["width"], report["height"]):
        raise ValueError("capture extent differs from report")
    sx, sy = width / 640, height / 360
    if sx < 1 or sy < 1:
        raise ValueError("capture does not resolve individual swatches")
    if tuple(data[:3]) != (255, 255, 255):
        raise ValueError("white background mismatch")
    pixels = source_pixels()
    rows, pair_maximum, pair_pixels = [], 0, 0
    for row in range(ROWS):
        samples, alpha_counts, maximum, checked = [], {"opaque": 0, "transparent": 0, "translucent": 0}, 0, 0
        for index, pixel in enumerate(pixels):
            expected = expected_color(pixel, (row // 2) % 2 == 1, report["path"] == "hdr")
            x0 = math.ceil((LEFT + index * CELL_WIDTH + 4) * sx)
            x1 = math.floor((LEFT + index * CELL_WIDTH + QUAD_WIDTH - 4) * sx)
            y0 = math.ceil((TOP + row * ROW_STEP + 3) * sy)
            y1 = math.floor((TOP + row * ROW_STEP + QUAD_HEIGHT - 3) * sy)
            if not (0 <= x0 < x1 <= width and 0 <= y0 < y1 <= height):
                raise ValueError("swatch interior is empty or outside the capture")
            sample = None
            for y in range(y0, y1):
                for x in range(x0, x1):
                    offset = (y * width + x) * 3
                    actual = tuple(data[offset:offset + 3])
                    error = max(abs(a - b) for a, b in zip(actual, expected))
                    if error > REFERENCE_TOLERANCE:
                        raise ValueError(f"{row_name(row)} swatch {index} pixel ({x},{y}) {actual} != {expected}, error {error}")
                    if sample is None:
                        sample = actual
                    maximum = max(maximum, error)
                    checked += 1
                    alpha_counts["opaque" if pixel[3] == 255 else "transparent" if pixel[3] == 0 else "translucent"] += 1
                    if row % 2:
                        pair_y = y - round(ROW_STEP * sy)
                        other_offset = (pair_y * width + x) * 3
                        other = data[other_offset:other_offset + 3]
                        pair_error = max(abs(a - b) for a, b in zip(actual, other))
                        if pair_error > PAIR_TOLERANCE:
                            raise ValueError(f"{row_name(row)} linear control differs from sRGB")
                        pair_maximum = max(pair_maximum, pair_error)
                        pair_pixels += 1
            samples.append({"source": pixel, "actual": sample, "expected": expected})
        if not all(alpha_counts.values()):
            raise ValueError("missing alpha coverage")
        rows.append({"name": row_name(row), "pixelsChecked": checked, "maximumError": maximum,
                     "alphaPixelsChecked": alpha_counts, "samples": samples})
    return {"rows": rows, "pixelsChecked": sum(row["pixelsChecked"] for row in rows),
            "pairsChecked": pair_pixels, "maximumPairError": pair_maximum}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--probe", required=True, type=Path)
    parser.add_argument("--api", required=True, choices=("d3d11", "d3d12"))
    parser.add_argument("--expected-build-id", required=True)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    summary = {"status": "failed", "api": args.api, "referenceTolerance": REFERENCE_TOLERANCE,
               "pairTolerance": PAIR_TOLERANCE, "cases": []}
    try:
        probe = args.probe.resolve(strict=True)
        fingerprint = hashlib.sha256(probe.read_bytes()).hexdigest()
        summary["probeSha256"] = fingerprint
        for path in ("direct", "hdr"):
            case = {"path": path, "status": "failed"}
            summary["cases"].append(case)
            ppm = (args.output / f"{path}.ppm").resolve()
            report = launch([probe, args.api, path, ppm], args.output / f"{path}-process.json")
            identity = validate_report(report, args.api, path, args.expected_build_id)
            if summary.setdefault("sdk", identity) != identity:
                raise ValueError("SDK identity changed during the matrix")
            case.update(compare_capture(report, ppm))
            case.update(status="passed", report=report)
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
