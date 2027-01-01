"""Check installed-SDK BC7 mode 5/6 payloads on an explicitly selected GPU API.

This is a known-bitstream test, not a PNG-to-BC7 encoder. Only the two
single-subset modes below are decoded. Other BC7 modes fail closed.
"""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import tempfile

from check_bc_texture_gpu import compare_capture, launch, report_identity

WEIGHTS_2 = (0, 21, 43, 64)
WEIGHTS_4 = (0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64)


def decode_block(block):
    """BC7 little-endian fields, endpoint unquantization and integer interpolation."""
    if len(block) != 16:
        raise ValueError("BC7 requires exactly 16 bytes per block")
    bits, position = int.from_bytes(block, "little"), 0

    def take(count):
        nonlocal position
        result = (bits >> position) & ((1 << count) - 1)
        position += count
        return result

    mode = 0
    while mode < 8 and take(1) == 0:
        mode += 1
    if mode not in (5, 6):
        raise ValueError("only BC7 modes 5 and 6 are covered by this reference")
    rotation = take(2) if mode == 5 else 0
    endpoints = [[0] * 4, [0] * 4]
    for channel in range(4):
        precision = 8 if mode == 5 and channel == 3 else 7
        for endpoint in endpoints:
            value = take(precision)
            endpoint[channel] = ((value << 1) | (value >> 6)) if precision == 7 and mode == 5 else value
    if mode == 6:
        for endpoint in endpoints:
            pbit = take(1)
            endpoint[:] = [(value << 1) | pbit for value in endpoint]
    precision = 2 if mode == 5 else 4
    indices = [take(precision - (pixel == 0)) for pixel in range(16)]
    alpha_indices = [take(2 - (pixel == 0)) for pixel in range(16)] if mode == 5 else indices
    if position != 128:
        raise ValueError("BC7 field accounting did not consume one block")
    weights = WEIGHTS_2 if mode == 5 else WEIGHTS_4
    pixels = []
    for color_index, alpha_index in zip(indices, alpha_indices):
        rgba = []
        for channel in range(4):
            weight = weights[alpha_index if channel == 3 else color_index]
            rgba.append(((64 - weight) * endpoints[0][channel] + weight * endpoints[1][channel] + 32) >> 6)
        if rotation:
            rgba[3], rgba[rotation - 1] = rgba[rotation - 1], rgba[3]
        pixels.append(tuple(rgba))
    return pixels, mode, rotation


def decode_level(data, width, height):
    columns, rows = (width + 3) // 4, (height + 3) // 4
    if width <= 0 or height <= 0 or len(data) != columns * rows * 16:
        raise ValueError("invalid BC7 level extent or byte count")
    pixels = [None] * (width * height)
    modes, rotations = set(), set()
    for by in range(rows):
        for bx in range(columns):
            offset = (by * columns + bx) * 16
            block, mode, rotation = decode_block(data[offset:offset + 16])
            modes.add(mode)
            if mode == 5:
                rotations.add(rotation)
            for py in range(min(4, height - by * 4)):
                for px in range(min(4, width - bx * 4)):
                    pixels[(by * 4 + py) * width + bx * 4 + px] = block[py * 4 + px]
    return pixels, modes, rotations


def decode_payload(data):
    if len(data) < 40:
        raise ValueError("truncated Texture2D payload")
    version, width, height, pixel_format = struct.unpack_from("<4H", data)
    color_space, count, wrap_u, wrap_v, min_filter, mag_filter, mip_filter, reserved = data[8:16]
    total_bytes, *padding = struct.unpack_from("<4I", data, 16)
    if (version != 2 or pixel_format != 4 or color_space != 1 or
            not (1 <= width <= 16384 and 1 <= height <= 16384) or
            count not in (1, max(width, height).bit_length()) or
            (wrap_u, wrap_v, min_filter, mag_filter, mip_filter) != (3, 3, 1, 1, 1 if count > 1 else 0) or
            reserved or any(padding) or 32 + 8 * count > len(data)):
        raise ValueError("expected a linear Point/Clamp BC7 Texture2D v2")
    end = 32 + 8 * count
    if len(data) - end != total_bytes:
        raise ValueError("Texture2D total byte count mismatch")
    levels, modes, rotations = [], set(), set()
    for index in range(count):
        offset, size = struct.unpack_from("<II", data, 32 + 8 * index)
        if offset != end or offset + size > len(data):
            raise ValueError("invalid BC7 mip descriptor")
        decoded, level_modes, level_rotations = decode_level(data[offset:offset + size], width, height)
        levels.append((width, height, decoded))
        modes.update(level_modes)
        rotations.update(level_rotations)
        end = offset + size
        width, height = max(1, width // 2), max(1, height // 2)
    if end != len(data):
        raise ValueError("trailing BC7 payload bytes")
    return levels, sorted(modes), sorted(rotations)


def make_block(mode, variant, salt=0):
    """Author fixture fields and expected texels before packing the bitstream.

    Mode 5 variants select RGBA rotations. Mode 6 variants select all four
    combinations of endpoint p-bits. This only creates test vectors.
    """
    if mode not in (5, 6) or variant not in range(4):
        raise ValueError("invalid BC7 test mode or variant")
    low = [(9 + salt * 13) % 128, (37 + salt * 7) % 128, (73 + salt * 11) % 128, 0]
    high = [(109 + salt * 5) % 128, (83 + salt * 17) % 128, (22 + salt * 3) % 128, 255 if mode == 5 else 127]
    precision = 2 if mode == 5 else 4
    indices = [(pixel + salt * 3) % (1 << precision) for pixel in range(16)]
    indices[0] &= (1 << (precision - 1)) - 1
    alpha_indices = [((pixel % 4) * 3 + pixel // 4 + salt) % 4 for pixel in range(16)]
    alpha_indices[0] &= 1
    if mode == 5:
        endpoints = [tuple((value * 2 + value // 64) if channel < 3 else value
                           for channel, value in enumerate(endpoint)) for endpoint in (low, high)]
        weights = WEIGHTS_2
    else:
        endpoints = [tuple(value * 2 + ((variant >> endpoint_index) & 1) for value in endpoint)
                     for endpoint_index, endpoint in enumerate((low, high))]
        alpha_indices = indices
        weights = WEIGHTS_4
    expected = []
    for color_index, alpha_index in zip(indices, alpha_indices):
        texel = tuple((a * (64 - weights[alpha_index if channel == 3 else color_index]) +
                       b * weights[alpha_index if channel == 3 else color_index] + 32) // 64
                      for channel, (a, b) in enumerate(zip(*endpoints)))
        if mode == 5 and variant:
            channels = list(texel)
            channels[3], channels[variant - 1] = channels[variant - 1], channels[3]
            texel = tuple(channels)
        expected.append(texel)
    # The packer uses a bit list, separately from the reference reader's integer cursor.
    packed = []

    def put(value, count):
        if not 0 <= value < (1 << count):
            raise ValueError("test field exceeds BC7 precision")
        packed.extend((value >> bit) & 1 for bit in range(count))

    put(1 << mode, mode + 1)
    if mode == 5:
        put(variant, 2)
    for channel in range(4):
        for endpoint in (low, high):
            put(endpoint[channel], 8 if mode == 5 and channel == 3 else 7)
    if mode == 6:
        put(variant & 1, 1)
        put((variant >> 1) & 1, 1)
    for pixel, index in enumerate(indices):
        put(index, precision - (pixel == 0))
    if mode == 5:
        for pixel, index in enumerate(alpha_indices):
            put(index, 2 - (pixel == 0))
    if len(packed) != 128:
        raise ValueError("fixture did not author exactly one BC7 block")
    return bytes(sum(packed[byte * 8 + bit] << bit for bit in range(8)) for byte in range(16)), expected


def make_payload(width, height, specs, mips):
    if not (1 <= width <= 16384 and 1 <= height <= 16384) or not specs:
        raise ValueError("invalid fixture extent or block specifications")
    count = max(width, height).bit_length() if mips else 1
    header = struct.pack("<4H8B4I", 2, width, height, 4, 1, count, 3, 3, 1, 1,
                         1 if count > 1 else 0, 0, 0, 0, 0, 0)
    levels, data, descriptors = [], bytearray(), bytearray()
    for level in range(count):
        encoded, expected = bytearray(), [None] * (width * height)
        columns, rows = (width + 3) // 4, (height + 3) // 4
        for by in range(rows):
            for bx in range(columns):
                mode, variant = specs[(by * columns + bx) % len(specs)]
                block, pixels = make_block(mode, variant, level * 7 + by * columns + bx)
                encoded.extend(block)
                for py in range(min(4, height - by * 4)):
                    for px in range(min(4, width - bx * 4)):
                        expected[(by * 4 + py) * width + bx * 4 + px] = pixels[py * 4 + px]
        descriptors.extend(struct.pack("<II", 32 + 8 * count + len(data), len(encoded)))
        data.extend(encoded)
        levels.append((width, height, expected))
        width, height = max(1, width // 2), max(1, height // 2)
    header = bytearray(header)
    struct.pack_into("<I", header, 16, len(data))
    return bytes(header + descriptors + data), levels


def fixtures():
    modes = [(5, variant) for variant in range(4)] + [(6, variant) for variant in range(4)]
    return ([(f"mode{mode}-variant{variant}", 4, 4, [(mode, variant)]) for mode, variant in modes] +
            [("mixed-blocks", 8, 8, modes), ("aligned-npot", 12, 8, modes),
             ("edge", 5, 3, modes), ("tiny", 1, 1, [(6, 3)])])


def check_identity(report, api, expected_build_id):
    identity = report_identity(report, api)
    if identity != {"sdkVersion": "0.6.0", "sdkBuildId": expected_build_id, "sdkConfiguration": "Release"}:
        raise ValueError("BC7 probe does not link the expected installed Release SDK")
    return identity


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assetc", required=True, type=Path)
    parser.add_argument("--probe", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--temporary-root", required=True, type=Path)
    parser.add_argument("--api", required=True, choices=("d3d11", "d3d12"))
    parser.add_argument("--expected-build-id", required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    summary = {"status": "error", "api": args.api, "format": "bc7", "tolerance": 1, "cases": []}
    try:
        summary["executables"] = {name: {"path": str(path.resolve()),
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest()}
            for name, path in (("assetc", args.assetc), ("probe", args.probe))}
        with tempfile.TemporaryDirectory(prefix="bc7-gpu-", dir=args.temporary_root) as directory:
            work = Path(directory)
            summary["temporaryDirectory"] = str(work)
            for fixture, width, height, specs in fixtures():
                for mips in (False, True):
                    name = f"{fixture}-mips-{'on' if mips else 'off'}"
                    row = {"name": name, "status": "error"}
                    summary["cases"].append(row)
                    try:
                        payload, expected = make_payload(width, height, specs, mips)
                        decoded, modes, rotations = decode_payload(payload)
                        if decoded != expected:
                            raise ValueError("reference decoder disagrees with authored texels")
                        raw = work / f"{name}.bin"
                        raw.write_bytes(payload)
                        recipe = work / f"{name}.recipe"
                        recipe.write_text(f"platform WindowsX64\nasset Texture2D 1234567890abcdef1234567890abcdef {raw.name}\n", encoding="utf-8")
                        root = work / name
                        launch([args.assetc, "--out", root, "--recipe", recipe], args.output / f"{name}-cook.json")
                        ppm, copied = args.output / f"{name}.ppm", args.output / f"{name}.bin"
                        report = launch([args.probe, root, ppm, copied, args.api], args.output / f"{name}-gpu.json")
                        identity = check_identity(report, args.api, args.expected_build_id)
                        if summary.setdefault("sdk", identity) != identity:
                            raise ValueError("linked SDK changed during BC7 matrix")
                        if copied.read_bytes() != payload:
                            raise ValueError("recipe, package or load changed the BC7 payload")
                        if (report["format"], report["levels"], report["textureWidth"], report["textureHeight"]) != (
                                4, len(expected), width, height):
                            raise ValueError("BC7 texture metadata mismatch")
                        row.update(modes=modes, rotations=rotations, payloadSha256=hashlib.sha256(payload).hexdigest(), report=report)
                        rejected = width % 4 != 0 or height % 4 != 0
                        if report["uploadRejected"] != rejected:
                            raise ValueError("Direct3D BC7 extent rejection mismatch")
                        if rejected:
                            if ppm.exists() or report["frames"] != 1 or report["retired"] or report["uploadedLevels"]:
                                raise ValueError("rejected BC7 upload produced frame or resource evidence")
                            row.update(status="ok", kind="rejection")
                        else:
                            if report["frames"] != 24 or not report["retired"] or report["uploadedLevels"] != len(expected):
                                raise ValueError("BC7 lifecycle or mip upload evidence is incomplete")
                            row.update(compare_capture(report, ppm, expected), status="ok", kind="pixels")
                    except (ValueError, OSError, KeyError, struct.error) as error:
                        row["error"] = str(error)
            summary["temporaryBytesBeforeCleanup"] = sum(p.stat().st_size for p in work.rglob("*") if p.is_file())
        summary["temporaryDirectoryRemoved"] = not work.exists()
        summary["alphaPixelsChecked"] = {category: sum(row.get("baseAlphaPixelsChecked", {}).get(category, 0)
            for row in summary["cases"]) for category in ("opaque", "transparent", "translucent")}
        summary["modesChecked"] = sorted({mode for row in summary["cases"] if row.get("kind") == "pixels" for mode in row["modes"]})
        summary["rotationsChecked"] = sorted({rotation for row in summary["cases"] if row.get("kind") == "pixels" for rotation in row["rotations"]})
        if (not all(summary["alphaPixelsChecked"].values()) or summary["modesChecked"] != [5, 6] or
                summary["rotationsChecked"] != [0, 1, 2, 3]):
            raise ValueError("BC7 matrix has incomplete mode, rotation or alpha coverage")
        summary["status"] = "ok" if summary["temporaryDirectoryRemoved"] and all(
            row["status"] == "ok" for row in summary["cases"]) else "error"
    except (ValueError, OSError) as error:
        summary["error"] = str(error)
    (args.output / "summary.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(json.dumps(summary, indent=2))
    return 0 if summary["status"] == "ok" else 1


if __name__ == "__main__":
    raise SystemExit(main())
