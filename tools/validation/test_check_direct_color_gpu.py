"""Reference and failure-detection tests. No GPU processes are launched."""

import math
from pathlib import Path
import tempfile
import unittest

import check_direct_color_gpu as gate


class DirectColorTests(unittest.TestCase):
    def report(self, scale=1):
        return dict(status="ok", api="d3d12", sdkVersion="0.6.0", sdkBuildId="fixture",
                    sdkConfiguration="Release", frames=24, retired=2, layoutsMatched=True, resolverCalls=48,
                    releasedPins=96, swatches=274, width=int(640 * scale), height=int(240 * scale),
                    logicalWidth=640, logicalHeight=240)

    def capture(self, root, scale=1, transform=None):
        report = self.report(scale)
        width, height = report["width"], report["height"]
        data = bytearray(b"\xff" * (width * height * 3))
        pixels = gate.source_pixels()
        for row, top in enumerate(gate.ROW_TOPS):
            for y in range(math.ceil(top * scale), math.floor((top + gate.ROW_HEIGHT) * scale)):
                for x in range(math.ceil(gate.LEFT * scale), math.floor((gate.LEFT + len(pixels) * gate.SWATCH_WIDTH) * scale)):
                    index = math.floor(((x + 0.5) / scale - gate.LEFT) / gate.SWATCH_WIDTH)
                    if not 0 <= index < len(pixels):
                        continue
                    rgb = gate.over_white(pixels[index], row >= 3)
                    if transform:
                        rgb = transform(row, index, rgb)
                    offset = (y * width + x) * 3
                    data[offset:offset + 3] = bytes(rgb)
        path = Path(root) / "capture.ppm"
        path.write_bytes(f"P6\n{width} {height}\n255\n".encode() + data)
        return report, path

    def test_known_srgb_values_and_unchanged_alpha(self):
        self.assertEqual(gate.over_white((54, 199, 188, 255), True), (9, 146, 128))
        self.assertEqual(gate.over_white((21, 20, 39, 255), True), (2, 2, 5))
        self.assertEqual(gate.over_white((21, 20, 39, 0), True), (255, 255, 255))
        self.assertEqual(gate.over_white((54, 199, 188, 128), False), (154, 227, 221))

    def test_all_input_bytes_and_alpha_edges(self):
        pixels = gate.source_pixels()
        self.assertEqual(len(pixels), 274)
        for channel in range(3):
            self.assertEqual({p[channel] for p in pixels[:256]}, set(range(256)))
        self.assertEqual({p[3] for p in pixels[256:]}, {0, 1, 32, 64, 127, 128, 192, 254, 255})

    def test_integer_and_fractional_scale_capture(self):
        with tempfile.TemporaryDirectory() as root:
            for scale in (1, 1.25, 2):
                with self.subTest(scale=scale):
                    report, path = self.capture(root, scale)
                    result = gate.compare_capture(report, path)
                    self.assertEqual(len(result["rows"]), 5)
                    self.assertTrue(all(row["maximumError"] == 0 for row in result["rows"]))
                    self.assertGreater(result["pixelsChecked"], 0)

    def test_raw_opaque_off_by_one_fails(self):
        with tempfile.TemporaryDirectory() as root:
            report, path = self.capture(root, transform=lambda row, i, rgb: (rgb[0] + 1, *rgb[1:])
                                        if row == 1 and i == 40 else rgb)
            with self.assertRaisesRegex(ValueError, "ImageLinear"):
                gate.compare_capture(report, path)

    def test_missing_decode_fails(self):
        with tempfile.TemporaryDirectory() as root:
            report, path = self.capture(root, transform=lambda row, i, rgb: gate.over_white(gate.source_pixels()[i], False)
                                        if row == 3 else rgb)
            with self.assertRaisesRegex(ValueError, "ImageSrgb"):
                gate.compare_capture(report, path)

    def test_double_premultiply_fails(self):
        with tempfile.TemporaryDirectory() as root:
            def transform(row, i, rgb):
                if row != 0 or i != 270:
                    return rgb
                r, g, b, a = gate.source_pixels()[i]
                return gate.over_white((r * a // 255, g * a // 255, b * a // 255, a), False)
            report, path = self.capture(root, transform=transform)
            with self.assertRaisesRegex(ValueError, "SpriteLinear"):
                gate.compare_capture(report, path)

    def test_hardware_rounding_tolerance(self):
        with tempfile.TemporaryDirectory() as root:
            report, path = self.capture(root, transform=lambda row, i, rgb: (rgb[0] + 1, *rgb[1:])
                                        if row == 3 and i == 40 else rgb)
            self.assertEqual(gate.compare_capture(report, path)["rows"][3]["maximumError"], 1)

    def test_background_and_truncated_capture_fail(self):
        with tempfile.TemporaryDirectory() as root:
            report, path = self.capture(root)
            original = path.read_bytes()
            header_end = original.index(b"255\n") + 4
            path.write_bytes(original[:header_end] + b"\x00" + original[header_end + 1:])
            with self.assertRaisesRegex(ValueError, "background"):
                gate.compare_capture(report, path)
            path.write_bytes(original[:-1])
            with self.assertRaisesRegex(ValueError, "PPM"):
                gate.compare_capture(report, path)

    def test_identity_backend_and_lifecycle(self):
        report = self.report()
        self.assertEqual(gate.validate_report(report, "d3d12", "fixture")["sdkBuildId"], "fixture")
        for field, value in (("api", "d3d11"), ("sdkBuildId", "stale"), ("sdkConfiguration", ""),
                             ("retired", 1), ("frames", 23), ("layoutsMatched", False),
                             ("releasedPins", 0), ("resolverCalls", 0), ("swatches", 273),
                             ("logicalHeight", 100), ("width", 0)):
            with self.subTest(field=field), self.assertRaises(ValueError):
                gate.validate_report(dict(report, **{field: value}), "d3d12", "fixture")


if __name__ == "__main__":
    unittest.main()
