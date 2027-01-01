"""Compare installed-SDK Sprite2D readbacks with independent BC1/BC3 references."""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import time
import zlib


def color_palette(c0, c1, transparent_mode):
    def rgb565(value):
        r, g, b = (value >> 11) & 31, (value >> 5) & 63, value & 31
        return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2), 255)
    a, b = rgb565(c0), rgb565(c1)
    if transparent_mode and c0 <= c1:
        return [a, b, tuple((a[i] + b[i]) // 2 for i in range(3)) + (255,), (0, 0, 0, 0)]
    return [a, b, tuple((2 * a[i] + b[i]) // 3 for i in range(3)) + (255,),
            tuple((a[i] + 2 * b[i]) // 3 for i in range(3)) + (255,)]


def decode_blocks(data, width, height, bc3):
    """Decode BC blocks independently of Tina and its compression dependency."""
    columns, rows = (width + 3) // 4, (height + 3) // 4
    block_bytes = 16 if bc3 else 8
    if width <= 0 or height <= 0 or len(data) != columns * rows * block_bytes:
        raise ValueError("invalid BC level extent or byte count")
    pixels = [None] * (width * height)
    for by in range(rows):
        for bx in range(columns):
            offset = (by * columns + bx) * block_bytes
            if bc3:
                a0, a1 = data[offset:offset + 2]
                if a0 > a1:
                    alphas = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
                else:
                    alphas = [a0, a1] + [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)] + [0, 255]
                alpha_indices = int.from_bytes(data[offset + 2:offset + 8], "little")
            c0, c1, indices = struct.unpack_from("<HHI", data, offset + (8 if bc3 else 0))
            palette = color_palette(c0, c1, transparent_mode=not bc3)
            for py in range(4):
                for px in range(4):
                    x, y = bx * 4 + px, by * 4 + py
                    if x < width and y < height:
                        index = py * 4 + px
                        color = palette[(indices >> (2 * index)) & 3]
                        alpha = alphas[(alpha_indices >> (3 * index)) & 7] if bc3 else color[3]
                        pixels[y * width + x] = color[:3] + (alpha,)
    return pixels


def decode_bc1(data, width, height):
    return decode_blocks(data, width, height, bc3=False)


def decode_bc3(data, width, height):
    return decode_blocks(data, width, height, bc3=True)


def decode_payload(data):
    if len(data) < 32:
        raise ValueError("truncated Texture2D header")
    version, width, height, pixel_format = struct.unpack_from("<4H", data)
    color_space, count = data[8:10]
    if (version != 2 or color_space != 1 or pixel_format not in (1, 2, 3) or
            not (1 <= width <= 16384 and 1 <= height <= 16384) or
            not (1 <= count <= max(width, height).bit_length()) or 32 + 8 * count > len(data)):
        raise ValueError("expected linear RGBA8, BC1 or BC3 Texture2D v2")
    if count > 1 and count != max(width, height).bit_length():
        raise ValueError("incomplete mip chain")
    levels, end = [], 32 + 8 * count
    for index in range(count):
        offset, size = struct.unpack_from("<II", data, 32 + index * 8)
        if offset != end or offset + size > len(data):
            raise ValueError("invalid mip descriptor")
        encoded = data[offset:offset + size]
        if pixel_format in (2, 3):
            pixels = (decode_bc1 if pixel_format == 2 else decode_bc3)(encoded, width, height)
        else:
            if size != width * height * 4:
                raise ValueError("invalid RGBA8 byte count")
            pixels = list(struct.iter_unpack("4B", encoded))
        levels.append((width, height, pixels))
        end = offset + size
        width, height = max(1, width // 2), max(1, height // 2)
    if end != len(data):
        raise ValueError("trailing payload bytes")
    return pixel_format, levels


def write_png(path, width, height, pixels):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = b"".join(b"\0" + bytes(channel for pixel in pixels[y * width:(y + 1) * width]
                                      for channel in pixel) for y in range(height))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def read_ppm(path):
    header, dimensions, maximum, pixels = path.read_bytes().split(b"\n", 3)
    width, height = map(int, dimensions.split())
    if header != b"P6" or maximum != b"255" or len(pixels) != width * height * 3:
        raise ValueError("invalid or incomplete PPM")
    return width, height, pixels


def compare_capture(report, ppm_path, levels, tolerance=1):
    width, height, pixels = read_ppm(ppm_path)
    if (width, height) != (report["width"], report["height"]):
        raise ValueError("capture extent differs from report")
    background = tuple(report[f"background{channel}"] for channel in "RGB")
    if any(not isinstance(channel, int) or not 0 <= channel <= 255 for channel in background):
        raise ValueError("invalid background color")
    bx, by = report["backgroundX"], report["backgroundY"]
    if not (0 <= bx < width and 0 <= by < height):
        raise ValueError("background probe is outside capture")
    start = (by * width + bx) * 3
    if tuple(pixels[start:start + 3]) != background:
        raise ValueError("background pixel mismatch")

    def composite(pixel):
        return tuple((channel * pixel[3] + clear * (255 - pixel[3]) + 127) // 255
                     for channel, clear in zip(pixel[:3], background))

    tw, th, decoded = levels[0]
    extent, x0, y0 = report["baseExtent"], report["baseX"], report["baseY"]
    if x0 < 0 or y0 < 0 or x0 + extent > width or y0 + extent > height:
        raise ValueError("magnification box is outside capture")
    checked, mismatches, maximum_error = 0, 0, 0
    alpha_counts = {"opaque": 0, "transparent": 0, "translucent": 0}
    for y in range(extent):
        v = (y + 0.5) * th / extent
        if min(v % 1, 1 - v % 1) * extent / th < 1.5:
            continue
        for x in range(extent):
            u = (x + 0.5) * tw / extent
            if min(u % 1, 1 - u % 1) * extent / tw < 1.5:
                continue
            texel = decoded[int(v) * tw + int(u)]
            expected = composite(texel)
            start = ((y0 + y) * width + x0 + x) * 3
            error = max(abs(a - b) for a, b in zip(pixels[start:start + 3], expected))
            checked += 1
            alpha_counts["opaque" if texel[3] == 255 else "transparent" if texel[3] == 0 else "translucent"] += 1
            maximum_error = max(maximum_error, error)
            mismatches += error > tolerance
    if not checked or mismatches:
        raise ValueError(f"base pixel mismatch: {mismatches}/{checked}, max error {maximum_error}")
    result = {"basePixelsChecked": checked, "baseMaximumError": maximum_error,
              "baseAlphaPixelsChecked": alpha_counts}
    if len(levels) > 1:
        mw, mh, minimum = levels[-1]
        if (mw, mh) != (1, 1):
            raise ValueError("fixture is missing its final 1x1 mip")
        x, y = report["minX"], report["minY"]
        if not (0 <= x < width and 0 <= y < height):
            raise ValueError("minification pixel is outside capture")
        start = (y * width + x) * 3
        actual, expected = tuple(pixels[start:start + 3]), composite(minimum[0])
        if max(abs(a - b) for a, b in zip(actual, expected)) > tolerance:
            raise ValueError(f"final mip mismatch: expected {expected}, got {actual}")
        result.update(minifiedActual=actual, minifiedExpected=expected)
    return result


def launch(command, log):
    started = time.perf_counter()
    try:
        process = subprocess.Popen(list(map(str, command)), stdin=subprocess.DEVNULL,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    except OSError as error:
        log.write_text(json.dumps({"command": list(map(str, command)), "launchError": str(error)}), encoding="utf-8")
        raise ValueError(f"process launch failed, see {log}") from error
    timed_out = False
    try:
        stdout, stderr = process.communicate(timeout=120)
    except subprocess.TimeoutExpired:
        timed_out = True
        process.kill()
        stdout, stderr = process.communicate()
    record = {"command": list(map(str, command)), "pid": process.pid, "exitCode": process.returncode,
              "elapsedSeconds": time.perf_counter() - started, "timedOut": timed_out,
              "stdout": repr(stdout), "stderr": repr(stderr)}
    log.write_text(json.dumps(record, indent=2), encoding="utf-8")
    if timed_out or process.returncode != 0:
        raise ValueError(f"process failed, see {log}")
    try:
        report = json.loads(stdout.decode("utf-8"))
    except (ValueError, UnicodeDecodeError) as error:
        raise ValueError(f"invalid UTF-8 JSON, see {log}") from error
    if not isinstance(report, dict) or report.get("status") != "ok":
        raise ValueError(f"tool did not report success, see {log}")
    return report


def report_identity(report, api):
    if report.get("api") != api:
        raise ValueError("GPU report differs from the requested graphics API")
    identity = {key: report.get(key) for key in ("sdkVersion", "sdkBuildId", "sdkConfiguration")}
    if any(not isinstance(value, str) or not value for value in identity.values()):
        raise ValueError("GPU report has no complete linked SDK identity")
    return identity


def argument_parser():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assetc", required=True, type=Path)
    parser.add_argument("--probe", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--temporary-root", required=True, type=Path)
    parser.add_argument("--compression", required=True, choices=("bc1", "bc3"))
    parser.add_argument("--api", required=True, choices=("d3d11", "d3d12"))
    return parser


def main():
    args = argument_parser().parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    summary = {"status": "error", "api": args.api, "compression": args.compression,
               "tolerance": 1, "cases": []}
    try:
        summary["executables"] = {name: {"path": str(path.resolve()),
                                            "sha256": hashlib.sha256(path.read_bytes()).hexdigest()}
                                  for name, path in (("assetc", args.assetc), ("probe", args.probe))}
        with tempfile.TemporaryDirectory(prefix=f"{args.compression}-gpu-", dir=args.temporary_root) as directory:
            work = Path(directory)
            summary["temporaryDirectory"] = str(work)
            colors = [(231, 44, 77, 255), (30, 201, 88, 255), (42, 73, 222, 255), (209, 173, 61, 255)]
            fixtures = [("blocks", 8, 8, [colors[(x // 4) + (y // 4) * 2] for y in range(8) for x in range(8)]),
                        ("aligned-npot", 12, 8, [colors[(x // 4 + y // 4) % 4] for y in range(8) for x in range(12)]),
                        ("edge", 5, 3, [colors[(x + y) % 4] for y in range(3) for x in range(5)]),
                        ("tiny", 1, 1, [colors[0]])]
            if args.compression == "bc3":
                alphas = (96, 0, 48, 144, 192, 255, 224, 16)
                fixtures = [(name, w, h, [source[y * w + x][:3] + (alphas[(x + 3 * y) % len(alphas)],)
                                          for y in range(h) for x in range(w)])
                            for name, w, h, source in fixtures]
            for fixture, width, height, source in fixtures:
                png = work / f"{fixture}.png"
                write_png(png, width, height, source)
                for compression in ("rgba8", args.compression):
                    for mips in ("off", "on"):
                        name = f"{fixture}-{compression}-{mips}"
                        row = {"name": name, "status": "error"}
                        summary["cases"].append(row)
                        try:
                            root = work / name
                            launch([args.assetc, "--out", root, "--source-root", work, "--texture", png,
                                    "--texture-compression", compression, "--texture-color-space", "linear",
                                    "--texture-filter", "point", "--texture-mips", mips], args.output / f"{name}-cook.json")
                            ppm, payload = args.output / f"{name}.ppm", args.output / f"{name}.bin"
                            report = launch([args.probe, root, ppm, payload, args.api], args.output / f"{name}-gpu.json")
                            identity = report_identity(report, args.api)
                            if summary.setdefault("sdk", identity) != identity:
                                raise ValueError("linked SDK identity changed during the matrix")
                            pixel_format, levels = decode_payload(payload.read_bytes())
                            expected_levels = max(width, height).bit_length() if mips == "on" else 1
                            expected_format = {"rgba8": 1, "bc1": 2, "bc3": 3}[compression]
                            if (pixel_format, report["format"], report["levels"], len(levels)) != (
                                    expected_format, expected_format, expected_levels, expected_levels):
                                raise ValueError("format or mip count mismatch")
                            if (levels[0][:2] != (width, height) or
                                    (report["textureWidth"], report["textureHeight"]) != (width, height) or
                                    (compression == "rgba8" and levels[0][2] != source)):
                                raise ValueError("cooked base does not match source fixture")
                            if args.compression == "bc1" and any(pixel[3] != 255 for _, _, level in levels for pixel in level):
                                raise ValueError("opaque fixture decoded with transparency")
                            row["cookedBaseAlphaValues"] = sorted({pixel[3] for pixel in levels[0][2]})
                            expect_rejected = compression != "rgba8" and (width % 4 != 0 or height % 4 != 0)
                            if report["uploadRejected"] != expect_rejected:
                                raise ValueError("Direct3D BC base extent rejection did not match")
                            if expect_rejected:
                                if ppm.exists() or report["frames"] != 1 or report["retired"]:
                                    raise ValueError("rejected upload produced unexpected frame or resource evidence")
                                row.update(status="ok", kind="rejection", report=report)
                                continue
                            if report["uploadedLevels"] < expected_levels or not report["retired"]:
                                raise ValueError("upload or retirement evidence is incomplete")
                            row.update(compare_capture(report, ppm, levels), report=report, status="ok", kind="pixels")
                        except (ValueError, OSError, struct.error) as error:
                            row["error"] = str(error)
            summary["temporaryBytesBeforeCleanup"] = sum(path.stat().st_size for path in work.rglob("*") if path.is_file())
        summary["temporaryDirectoryRemoved"] = not work.exists()
        if args.compression == "bc3":
            summary["bc3AlphaPixelsChecked"] = {
                category: sum(row.get("baseAlphaPixelsChecked", {}).get(category, 0)
                              for row in summary["cases"] if f"-{args.compression}-" in row["name"])
                for category in ("opaque", "transparent", "translucent")}
            if not all(summary["bc3AlphaPixelsChecked"].values()):
                raise ValueError("BC3 matrix did not compare every alpha category")
        summary["status"] = "ok" if summary["temporaryDirectoryRemoved"] and all(
            row["status"] == "ok" for row in summary["cases"]) else "error"
    except (ValueError, OSError) as error:
        summary["error"] = str(error)
    (args.output / "summary.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(json.dumps(summary, indent=2))
    return 0 if summary["status"] == "ok" else 1


if __name__ == "__main__":
    raise SystemExit(main())
