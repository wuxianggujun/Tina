"""Known-block and negative pixel tests for the independent BC texture reference."""
from pathlib import Path
import contextlib
import io
import struct
import tempfile
import unittest

from check_bc_texture_gpu import (argument_parser, compare_capture, decode_bc1, decode_bc3,
                                  decode_payload, report_identity)


def bc3_block(a0, a1, alpha_indices, c0=0xF800, c1=0, color_indices=0):
    return bytes((a0, a1)) + alpha_indices.to_bytes(6, "little") + struct.pack("<HHI", c0, c1, color_indices)


def payload_header(width, height, pixel_format, levels=1):
    level_bytes = width * height * 4 if pixel_format == 1 else ((width + 3) // 4) * ((height + 3) // 4) * (8 if pixel_format == 2 else 16)
    return struct.pack("<4H8B4I", 2, width, height, pixel_format, 1, levels, 3, 3, 1, 1,
                       1 if levels > 1 else 0, 0, level_bytes, 0, 0, 0)


class DecoderTests(unittest.TestCase):
    def test_four_color_selectors_and_row_order(self):
        block = struct.pack("<HHI", 0xF800, 0x001F, 0xE4E4E4E4)
        row = [(255, 0, 0, 255), (0, 0, 255, 255), (170, 0, 85, 255), (85, 0, 170, 255)]
        self.assertEqual(decode_bc1(block, 4, 4), row * 4)

    def test_three_color_transparent_mode(self):
        block = struct.pack("<HHI", 0, 0xFFFF, 0xE4E4E4E4)
        self.assertEqual(decode_bc1(block, 4, 1), [(0, 0, 0, 255), (255, 255, 255, 255),
                                                (127, 127, 127, 255), (0, 0, 0, 0)])

    def test_npot_crops_block_padding(self):
        red = struct.pack("<HHI", 0xF800, 0, 0)
        green = struct.pack("<HHI", 0x07E0, 0, 0)
        self.assertEqual(decode_bc1(red + green, 5, 3),
                         ([(255, 0, 0, 255)] * 4 + [(0, 255, 0, 255)]) * 3)

    def test_invalid_level_size_is_rejected(self):
        for data, width, height in ((b"", 4, 4), (bytes(8), 5, 3), (bytes(8), 0, 1)):
            with self.subTest(width=width, height=height), self.assertRaises(ValueError):
                decode_bc1(data, width, height)

    def test_payload_decode_and_truncation(self):
        header = payload_header(1, 1, 2)
        payload = header + struct.pack("<IIHHI", 40, 8, 0xF800, 0, 0)
        self.assertEqual(decode_payload(payload), (2, [(1, 1, [(255, 0, 0, 255)])]))
        for bad in (payload[:-1], payload + b"\0", bytes(31)):
            with self.subTest(size=len(bad)), self.assertRaises(ValueError):
                decode_payload(bad)

    def test_bc3_eight_alpha_selectors_and_bit_order(self):
        indices = sum((i % 8) << (3 * i) for i in range(16))
        pixels = decode_bc3(bc3_block(240, 30, indices), 4, 4)
        self.assertEqual([pixel[3] for pixel in pixels], [240, 30, 210, 180, 150, 120, 90, 60] * 2)
        self.assertTrue(all(pixel[:3] == (255, 0, 0) for pixel in pixels))

    def test_bc3_six_alpha_mode_keeps_explicit_zero_and_255(self):
        indices = sum((i % 8) << (3 * i) for i in range(16))
        pixels = decode_bc3(bc3_block(20, 220, indices), 4, 4)
        self.assertEqual([pixel[3] for pixel in pixels], [20, 220, 60, 100, 140, 180, 0, 255] * 2)

    def test_bc3_equal_alpha_endpoints(self):
        indices = sum((i % 8) << (3 * i) for i in range(16))
        pixels = decode_bc3(bc3_block(128, 128, indices), 4, 4)
        self.assertEqual([pixel[3] for pixel in pixels], [128] * 6 + [0, 255] + [128] * 6 + [0, 255])

    def test_bc3_color_block_always_uses_four_colors(self):
        pixels = decode_bc3(bc3_block(255, 255, 0, 0, 0xFFFF, 0xE4E4E4E4), 4, 4)
        self.assertEqual(pixels, [(0, 0, 0, 255), (255, 255, 255, 255),
                                  (85, 85, 85, 255), (170, 170, 170, 255)] * 4)

    def test_bc3_block_order_and_npot_padding(self):
        data = bc3_block(128, 128, 0) + bc3_block(64, 64, 0, 0x07E0)
        self.assertEqual(decode_bc3(data, 5, 3),
                         ([(255, 0, 0, 128)] * 4 + [(0, 255, 0, 64)]) * 3)

    def test_bc3_invalid_level_size_is_rejected(self):
        for data, width, height in ((bytes(8), 4, 4), (bytes(16), 5, 3), (bytes(16), 0, 1)):
            with self.subTest(width=width, height=height), self.assertRaises(ValueError):
                decode_bc3(data, width, height)

    def test_payload_accepts_bc3_and_rgba8_alpha(self):
        bc3 = payload_header(1, 1, 3) + struct.pack("<II", 40, 16) + bc3_block(128, 128, 0)
        rgba = payload_header(1, 1, 1) + struct.pack("<II", 40, 4) + bytes((255, 0, 0, 128))
        for data, pixel_format in ((bc3, 3), (rgba, 1)):
            with self.subTest(pixel_format=pixel_format):
                self.assertEqual(decode_payload(data), (pixel_format, [(1, 1, [(255, 0, 0, 128)])]))

    def test_payload_rejects_incomplete_descriptors_and_mip_chain(self):
        for data in (payload_header(1, 1, 3), payload_header(0, 1, 3),
                     payload_header(8, 8, 3, 2) + bytes(16), payload_header(1, 1, 4) + bytes(24)):
            with self.subTest(data=data), self.assertRaises(ValueError):
                decode_payload(data)


class ApiSelectionTests(unittest.TestCase):
    arguments = ["--assetc", "assetc.exe", "--probe", "probe.exe", "--output", "evidence",
                 "--temporary-root", "temporary", "--compression", "bc3"]

    def test_backend_selection_is_explicit(self):
        for api in ("d3d11", "d3d12"):
            with self.subTest(api=api):
                self.assertEqual(argument_parser().parse_args(self.arguments + ["--api", api]).api, api)
        for extra in ([], ["--api", "automatic"], ["--api", "vulkan"]):
            with self.subTest(extra=extra), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                argument_parser().parse_args(self.arguments + extra)

    def test_report_requires_selected_api_and_linked_sdk_identity(self):
        report = {"api": "d3d12", "sdkVersion": "0.6.0", "sdkBuildId": "test-build",
                  "sdkConfiguration": "Release"}
        self.assertEqual(report_identity(report, "d3d12")["sdkBuildId"], "test-build")
        with self.assertRaisesRegex(ValueError, "graphics API"):
            report_identity(report, "d3d11")
        for key in ("sdkVersion", "sdkBuildId", "sdkConfiguration"):
            for value in (None, "", 7):
                with self.subTest(key=key, value=value), self.assertRaisesRegex(ValueError, "SDK identity"):
                    report_identity(dict(report, **{key: value}), "d3d12")


class CaptureTests(unittest.TestCase):
    report = {"width": 12, "height": 12, "baseX": 1, "baseY": 1, "baseExtent": 8,
              "minX": 10, "minY": 10, "backgroundR": 255, "backgroundG": 255,
              "backgroundB": 255, "backgroundX": 0, "backgroundY": 0}

    def write_frame(self, path, base, mip=None, background=(255, 255, 255)):
        pixels = bytearray(bytes(background) * 144)
        for y in range(1, 9):
            for x in range(1, 9):
                pixels[(y * 12 + x) * 3:(y * 12 + x) * 3 + 3] = bytes(base)
        pixels[(10 * 12 + 10) * 3:(10 * 12 + 10) * 3 + 3] = bytes(base if mip is None else mip)
        path.write_bytes(b"P6\n12 12\n255\n" + pixels)

    def test_pixel_comparison_rejects_wrong_capture_and_mip(self):
        with tempfile.TemporaryDirectory(prefix="bc-pixel-tests-") as directory:
            ppm = Path(directory) / "frame.ppm"
            self.write_frame(ppm, (255, 0, 0))
            red = (1, 1, [(255, 0, 0, 255)])
            self.assertGreater(compare_capture(self.report, ppm, [red, red])["basePixelsChecked"], 0)
            blue = (1, 1, [(0, 0, 255, 255)])
            with self.assertRaisesRegex(ValueError, "base pixel mismatch"):
                compare_capture(self.report, ppm, [blue])
            with self.assertRaisesRegex(ValueError, "final mip mismatch"):
                compare_capture(self.report, ppm, [red, blue])

    def test_alpha_composition_and_coverage_classification(self):
        with tempfile.TemporaryDirectory(prefix="bc-alpha-tests-") as directory:
            ppm = Path(directory) / "frame.ppm"
            for alpha, expected, category in ((0, (255, 255, 255), "transparent"),
                                               (127, (255, 128, 128), "translucent"),
                                               (255, (255, 0, 0), "opaque")):
                with self.subTest(alpha=alpha):
                    self.write_frame(ppm, expected)
                    level = (1, 1, [(255, 0, 0, alpha)])
                    result = compare_capture(self.report, ppm, [level, level])
                    self.assertEqual(result["baseAlphaPixelsChecked"][category], result["basePixelsChecked"])
                    self.assertEqual(result["baseMaximumError"], 0)
                    self.assertEqual(result["minifiedActual"], expected)

    def test_wrong_alpha_and_background_are_rejected(self):
        with tempfile.TemporaryDirectory(prefix="bc-alpha-negative-") as directory:
            ppm = Path(directory) / "frame.ppm"
            level = (1, 1, [(255, 0, 0, 127)])
            self.write_frame(ppm, (255, 0, 0))
            with self.assertRaisesRegex(ValueError, "base pixel mismatch"):
                compare_capture(self.report, ppm, [level])
            self.write_frame(ppm, (255, 128, 128), background=(0, 0, 0))
            with self.assertRaisesRegex(ValueError, "background pixel mismatch"):
                compare_capture(self.report, ppm, [level])


if __name__ == "__main__":
    unittest.main()
