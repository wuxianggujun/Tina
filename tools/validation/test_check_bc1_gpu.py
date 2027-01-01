"""Known-block tests for the independent BC1 pixel reference."""
from pathlib import Path
import struct
import tempfile
import unittest

from check_bc1_gpu import compare_capture, decode_bc1, decode_payload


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
        header = struct.pack("<4H8B4I", 2, 1, 1, 2, 1, 1, 3, 3, 1, 1, 0, 0, 8, 0, 0, 0)
        payload = header + struct.pack("<IIHHI", 40, 8, 0xF800, 0, 0)
        self.assertEqual(decode_payload(payload), (2, [(1, 1, [(255, 0, 0, 255)])]))
        for bad in (payload[:-1], payload + b"\0", bytes(31)):
            with self.subTest(size=len(bad)), self.assertRaises(ValueError):
                decode_payload(bad)

    def test_pixel_comparison_rejects_wrong_capture_and_mip(self):
        with tempfile.TemporaryDirectory(prefix="bc1-decoder-tests-") as directory:
            ppm = Path(directory) / "frame.ppm"
            ppm.write_bytes(b"P6\n8 8\n255\n" + bytes((255, 0, 0)) * 64)
            report = {"width": 8, "height": 8, "baseX": 0, "baseY": 0, "baseExtent": 8,
                      "minX": 7, "minY": 7}
            red = (1, 1, [(255, 0, 0, 255)])
            self.assertGreater(compare_capture(report, ppm, [red, red])["basePixelsChecked"], 0)
            blue = (1, 1, [(0, 0, 255, 255)])
            with self.assertRaisesRegex(ValueError, "base pixel mismatch"):
                compare_capture(report, ppm, [blue])
            with self.assertRaisesRegex(ValueError, "final mip mismatch"):
                compare_capture(report, ppm, [red, blue])


if __name__ == "__main__":
    unittest.main()
