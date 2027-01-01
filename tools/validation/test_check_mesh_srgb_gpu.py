import copy
from pathlib import Path
import tempfile
import unittest

import check_mesh_srgb_gpu as gate


def report(path="direct"):
    return {"status": "ok", "api": "d3d11", "path": path, "sdkVersion": "0.6.0",
            "sdkBuildId": "test", "sdkConfiguration": "Release", "frames": 24,
            "swatches": 24, "rows": 16, "logicalWidth": 640, "logicalHeight": 360,
            "width": 640, "height": 360, "retiredTextures": 2, "completedTextures": 2,
            "retiredMeshes": 48, "completedMeshes": 48, "clearedMaterials": 192,
            "uploadedTextureLevels": 2, "staticItems": 192, "skinnedItems": 192,
            "staticVisible": 192, "skinnedVisible": 192, "staticOnly": False,
            "pins": 18432, "releasedPins": 18432, "submitted": 24, "presented": 24,
            "postProcessChains": 24 if path == "hdr" else 0,
            "postProcessPasses": 24 if path == "hdr" else 0,
            "liveRenderTextures": 0, "peakLiveRenderTextures": 2 if path == "hdr" else 0}


def image(path):
    data = bytearray(b"\xff" * (640 * 360 * 3))
    for row in range(16):
        for i, pixel in enumerate(gate.source_pixels()):
            color = bytes(gate.expected_color(pixel, (row // 2) % 2 == 1, path == "hdr"))
            for y in range(16 + row * 20, 16 + row * 20 + 12):
                for x in range(16 + i * 24, 16 + i * 24 + 20):
                    offset = (y * 640 + x) * 3
                    data[offset:offset + 3] = color
    return data


class ReferenceTests(unittest.TestCase):
    def test_known_transfer_values(self):
        self.assertEqual(gate.decode(0), 0)
        self.assertEqual(gate.decode(255), 1)
        self.assertAlmostEqual(gate.decode(128), 0.21586050011389926)
        self.assertAlmostEqual(gate.decode(10), 10 / (255 * 12.92))
        self.assertAlmostEqual(gate.encode(0.0031308), 0.040449936)

    def test_every_byte_round_trips(self):
        for byte in range(256):
            self.assertAlmostEqual(gate.encode(gate.decode(byte)) * 255, byte, places=10)

    def test_source_alpha_is_not_gamma_decoded(self):
        self.assertEqual(gate.expected_color((0, 0, 0, 0), True, False), (255, 255, 255))
        self.assertEqual(gate.expected_color((0, 0, 0, 128), True, False), (135, 135, 135))
        self.assertEqual(gate.expected_color((0, 0, 0, 128), True, True), (188, 188, 188))

    def test_opaque_ignores_alpha(self):
        self.assertEqual(gate.expected_color((21, 20, 39, 0), False, False),
                         gate.expected_color((21, 20, 39, 255), False, True))

    def test_control_factor_restores_all_byte_radiances(self):
        import math
        for byte in range(256):
            value = gate.decode(byte)
            stored = math.ceil(value * 255)
            factor = value * 255 / stored if stored else 1
            self.assertGreaterEqual(factor, 0)
            self.assertLessEqual(factor, 1)
            self.assertAlmostEqual(stored / 255 * factor, value)

    def test_rows_and_fixtures_cover_all_intents(self):
        self.assertEqual(len(set(map(gate.row_name, range(16)))), 16)
        self.assertEqual(len(gate.source_pixels()), 24)
        self.assertEqual({p[3] for p in gate.source_pixels()}, {0, 1, 64, 128, 192, 254, 255})


class EvidenceTests(unittest.TestCase):
    def test_complete_reports(self):
        for path in ("direct", "hdr"):
            gate.validate_report(report(path), "d3d11", path, "test")

    def test_identity_and_lifecycle_corruption_rejected(self):
        changes = {"api": "d3d12", "sdkBuildId": "wrong", "sdkVersion": "0.5.0",
                   "sdkConfiguration": "Debug", "frames": 0, "rows": 15, "staticItems": 0,
                   "skinnedItems": 0, "completedTextures": 0, "completedMeshes": 0,
                   "clearedMaterials": 0, "releasedPins": 0, "presented": 0, "width": 0,
                   "logicalWidth": 639, "postProcessChains": 1, "uploadedTextureLevels": 1}
        for key, value in changes.items():
            with self.subTest(key=key), self.assertRaises(ValueError):
                broken = report()
                broken[key] = value
                gate.validate_report(broken, "d3d11", "direct", "test")

    def test_hdr_requires_chain_and_targets(self):
        for key in ("postProcessChains", "postProcessPasses", "peakLiveRenderTextures"):
            broken = report("hdr")
            broken[key] = 0
            with self.assertRaises(ValueError):
                gate.validate_report(broken, "d3d11", "hdr", "test")

    def test_hdr_targets_are_retired_before_state_exit(self):
        broken = report("hdr")
        broken["liveRenderTextures"] = 2
        with self.assertRaises(ValueError):
            gate.validate_report(broken, "d3d11", "hdr", "test")

    def compare(self, data, path="direct", metadata=None):
        with tempfile.TemporaryDirectory() as directory:
            ppm = Path(directory) / "capture.ppm"
            ppm.write_bytes(b"P6\n640 360\n255\n" + data)
            return gate.compare_capture(metadata or report(path), ppm)

    def test_exact_reference_captures(self):
        for path in ("direct", "hdr"):
            result = self.compare(image(path), path)
            self.assertEqual(result["pixelsChecked"], 27648)
            self.assertEqual(result["pairsChecked"], 13824)
            self.assertEqual(result["maximumPairError"], 0)

    def test_no_geometry_rejected(self):
        with self.assertRaises(ValueError):
            self.compare(bytearray(b"\xff" * (640 * 360 * 3)))

    def test_double_decode_rejected(self):
        data = image("direct")
        offset = ((16 + 4) * 640 + 16 + 8 * 24 + 4) * 3
        data[offset:offset + 3] = bytes((80, 80, 80))
        with self.assertRaises(ValueError):
            self.compare(data)

    def test_hdr_encoded_before_blend_rejected(self):
        with self.assertRaises(ValueError):
            self.compare(image("direct"), "hdr")

    def test_truncated_capture_rejected(self):
        with self.assertRaises(ValueError):
            self.compare(image("direct")[:-1])

    def test_capture_extent_mismatch_rejected(self):
        broken = copy.deepcopy(report())
        broken["width"] = 1280
        with self.assertRaises(ValueError):
            self.compare(image("direct"), metadata=broken)


if __name__ == "__main__":
    unittest.main()
