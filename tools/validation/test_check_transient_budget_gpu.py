"""Synthetic checks for the installed SDK transient budget GPU gate."""

import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import check_transient_budget_gpu as gate


def sample_report(fixture="sprite-vertex"):
    draws = 12 if fixture.startswith("sprite-") else 0
    vertex, index = (1024, 48) if fixture.endswith("-index") else (416, 128)
    return dict(status="ok", api="d3d11", fixture=fixture, sdkVersion="0.6.0", sdkBuildId="a" * 64,
                sdkConfiguration="Debug", width=112, height=64, frames=12, submitted=12, presented=12,
                skipped=0, rejected=24, rejectedByLimit=24, rejectedByBackend=0, lastCheckedFrameIndex=11,
                requestedVertexBytes=416, requestedIndexBytes=48, peakRequestedVertexBytes=624,
                peakRequestedIndexBytes=72, vertexLimitBytes=vertex, indexLimitBytes=index,
                vertexReservationBytes=vertex, indexReservationBytes=index,
                postProcessChains=12, postProcessPasses=48, spriteDraws=draws, pins=draws,
                releasedPins=draws, completedTextures=int(draws > 0), destroyedTargets=2, cleanupOk=True,
                liveResourcesAfterShutdown=0, liveRenderTexturesAfterShutdown=0,
                pendingRetirementsAfterShutdown=0, shutdownResourceImbalances=0)


def validate(report, fixture="sprite-vertex"):
    return gate.validate_report(report, "d3d11", fixture, "a" * 64, "Debug")


def write_image(path, change=None):
    pixels = bytearray(112 * 64 * 3)
    for y in range(8, 32):
        for x in range(8, 32):
            pixels[3 * (112 * y + x) + 1] = 255
            pixels[3 * (112 * y + x + 72) + 2] = 255
    if change:
        x, y, rgb = change
        offset = 3 * (112 * y + x)
        pixels[offset:offset + 3] = bytes(rgb)
    path.write_bytes(b"P6\n112 64\n255\n" + pixels)


class TransientBudgetTests(unittest.TestCase):
    def test_all_variants(self):
        for fixture in ("ui-vertex", "ui-index", "sprite-vertex", "sprite-index"):
            with self.subTest(fixture=fixture):
                self.assertEqual(validate(sample_report(fixture), fixture)["sdkConfiguration"], "Debug")

    def test_required_fields(self):
        for key in sample_report():
            with self.subTest(key=key), self.assertRaises(ValueError):
                report = sample_report()
                del report[key]
                validate(report)

    def test_wrong_identity_or_fixture(self):
        for key, value in dict(api="d3d12", sdkBuildId="b" * 64, sdkVersion="0.5.0",
                               sdkConfiguration="Release", fixture="ui-index").items():
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate({**sample_report(), key: value})

    def test_incorrect_accounting(self):
        for key, value in dict(rejectedByLimit=23, rejectedByBackend=1, submitted=13, presented=11,
                               lastCheckedFrameIndex=12, requestedVertexBytes=400, peakRequestedVertexBytes=416,
                               peakRequestedIndexBytes=48, vertexReservationBytes=1024, postProcessPasses=36,
                               releasedPins=11, pins=13, completedTextures=0, shutdownResourceImbalances=1,
                               pendingRetirementsAfterShutdown=1, liveRenderTexturesAfterShutdown=1,
                               cleanupOk=1, skipped=False, liveResourcesAfterShutdown=1).items():
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate({**sample_report(), key: value})

    def test_extent(self):
        for width, height in ((111, 64), (112, 63), (4097, 64), (112, 4097), (112.0, 64)):
            with self.subTest(width=width, height=height), self.assertRaises(ValueError):
                validate(dict(sample_report(), width=width, height=height))

    def test_pixels(self):
        with tempfile.TemporaryDirectory() as root:
            image = Path(root) / "valid.ppm"
            write_image(image, (31, 31, (0, 254, 0)))
            self.assertEqual(gate.compare_capture(sample_report(), image),
                             {"maximumError": 1, "pixelsChecked": 112 * 64})
            with self.assertRaises(ValueError):
                gate.compare_capture(dict(sample_report(), width=113), image)

    def test_missing_or_leaked_pixels(self):
        with tempfile.TemporaryDirectory() as root:
            image = Path(root) / "invalid.ppm"
            for change in ((8, 8, (0, 0, 0)), (103, 31, (0, 0, 0)), (40, 40, (255, 0, 255)),
                           (111, 63, (0, 2, 0))):
                with self.subTest(change=change), self.assertRaises(ValueError):
                    write_image(image, change)
                    gate.compare_capture(sample_report(), image)

    def test_matrix_detects_modified_binary_and_preserves_failure(self):
        with tempfile.TemporaryDirectory() as root:
            probe = Path(root) / "probe.exe"
            probe.write_bytes(b"original")
            output = Path(root) / "out"
            args = ["checker", "--api", "d3d11", "--configuration", "Debug", "--expected-build-id", "a" * 64,
                    "--probe", str(probe), "--output", str(output)]

            def run(command, log):
                write_image(command[3])
                probe.write_bytes(b"changed")
                return sample_report(command[2])

            with patch("sys.argv", args), patch.object(gate, "launch", run), patch("builtins.print"):
                self.assertEqual(gate.main(), 1)
                summary = json.loads((output / "summary.json").read_text(encoding="utf-8"))
                self.assertEqual(summary["status"], "failed")
                self.assertIn("probe changed", summary["error"])
                with self.assertRaises(FileExistsError):
                    gate.main()


if __name__ == "__main__":
    unittest.main()
