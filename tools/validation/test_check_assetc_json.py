"""Regression tests for actionable asset CLI JSON failures (no engine build or windows)."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

import check_assetc_texture_batch as checker


class JsonProcessTests(unittest.TestCase):
    executable = Path("C:/SDK with spaces/工具/tina_assetc.exe")

    def rejected(self, stdout, stderr=b"diagnostic\r\n", *, code=0, expected=0):
        result = subprocess.CompletedProcess([], code, stdout, stderr)
        with mock.patch.object(checker.subprocess, "run", return_value=result) as launch:
            with self.assertRaises(ValueError) as caught:
                checker.run_json(self.executable, "--texture", "地图 sheet.png", exit_code=expected)
        launch.assert_called_once()
        message = str(caught.exception)
        self.assertIn(json.dumps([str(self.executable), "--texture", "地图 sheet.png"]), message)
        self.assertIn(f"exit code = {code}, expected = {expected}", message)
        self.assertIn(f"stdout ({len(stdout)} bytes) = {stdout!r}", message)
        self.assertIn(f"stderr ({len(stderr)} bytes) = {stderr!r}", message)
        return message

    def test_success_requires_utf8_object_and_keeps_argv_boundaries(self):
        value = {"status": "ok", "out": "地图 sheet"}
        result = subprocess.CompletedProcess([], 0, json.dumps(value, ensure_ascii=False).encode() + b"\r\n",
                                             b"warning on stderr")
        with mock.patch.object(checker.subprocess, "run", return_value=result) as launch:
            self.assertEqual(checker.run_json(self.executable, "--out", Path("地图 sheet")), value)
        launch.assert_called_once_with(
            [str(self.executable), "--out", str(Path("地图 sheet"))], stdin=subprocess.DEVNULL,
            capture_output=True, timeout=30, check=False,
        )

    def test_expected_error_exit_still_requires_error_report(self):
        value = {"status": "error", "domain": 6, "code": 13}
        with mock.patch.object(checker.subprocess, "run",
                               return_value=subprocess.CompletedProcess([], 1, json.dumps(value).encode(), b"")):
            self.assertEqual(checker.run_json(self.executable, exit_code=1), value)

    def test_unexpected_exit_preserves_separate_streams(self):
        self.assertIn("unexpected process exit", self.rejected(b"partial\x00report", b"OS error\r\n", code=3))
        self.rejected(b'{"status":"error"}', code=1)
        self.rejected(b'{"status":"ok"}', expected=1)

    def test_empty_malformed_noisy_and_bom_output_are_rejected_without_retry(self):
        for stdout in (b"", b" \r\n", b'{"status":', b'log\n{"status":"ok"}',
                       b'{"status":"ok"}\n{}', b'\xef\xbb\xbf{"status":"ok"}'):
            with self.subTest(stdout=stdout):
                self.assertIn("invalid UTF-8 JSON report", self.rejected(stdout))

    def test_invalid_utf8_is_preserved_without_replacement_or_encoding_guess(self):
        for stdout in (b'{"status":"ok","name":"\xff"}', '{"status":"ok"}'.encode("utf-16")):
            with self.subTest(stdout=stdout):
                self.assertIn("invalid UTF-8 JSON report", self.rejected(stdout))

    def test_non_object_json_is_reported_with_process_evidence(self):
        for value in (None, [], 17, True, "ok"):
            with self.subTest(value=value):
                self.assertIn("JSON report must be an object", self.rejected(json.dumps(value).encode()))

    def test_missing_or_wrong_status_is_reported_with_process_evidence(self):
        for value in ({}, {"status": None}, {"status": "error"}, {"status": 0}):
            with self.subTest(value=value):
                self.assertIn("JSON status expected 'ok'", self.rejected(json.dumps(value).encode()))
        self.assertIn("JSON status expected 'error'", self.rejected(b'{"status":"ok"}', code=1, expected=1))

    def test_timeout_preserves_available_partial_bytes(self):
        for stdout, stderr in ((None, None), (b"", b""), (b"partial\xff", b"busy\r")):
            with self.subTest(stdout=stdout, stderr=stderr):
                error = subprocess.TimeoutExpired([str(self.executable)], 7, output=stdout, stderr=stderr)
                with mock.patch.object(checker.subprocess, "run", side_effect=error) as launch:
                    with self.assertRaises(ValueError) as caught:
                        checker.run_json(self.executable, timeout=7)
                launch.assert_called_once()
                message = str(caught.exception)
                self.assertIn("timed out after 7 seconds", message)
                self.assertIn("exit code = unavailable (timeout), expected = 0", message)
                self.assertIn(f"stdout ({len(stdout or b'')} bytes) = {stdout or b''!r}", message)
                self.assertIn(f"stderr ({len(stderr or b'')} bytes) = {stderr or b''!r}", message)
                self.assertIs(caught.exception.__cause__, error)

    def test_launch_error_identifies_unstarted_command(self):
        error = FileNotFoundError(2, "fixture tool missing")
        with mock.patch.object(checker.subprocess, "run", side_effect=error) as launch:
            with self.assertRaises(ValueError) as caught:
                checker.run_json(self.executable)
        launch.assert_called_once()
        message = str(caught.exception)
        self.assertIn("could not start process", message)
        self.assertIn(json.dumps([str(self.executable)]), message)
        self.assertIn("unavailable (not started)", message)
        self.assertIn("stdout (0 bytes) = b''", message)
        self.assertIn("stderr (0 bytes) = b''", message)
        self.assertIs(caught.exception.__cause__, error)


class RealPipeTests(unittest.TestCase):
    def test_real_utf8_stdout_stderr_and_spaced_argument(self):
        script = (
            "import json, sys; "
            "sys.stdout.buffer.write(json.dumps({'status':'ok','arg':sys.argv[1]}, ensure_ascii=False).encode('utf-8')); "
            "sys.stderr.buffer.write(b'warning\\r\\n')"
        )
        self.assertEqual(checker.run_json(Path(sys.executable), "-B", "-c", script, "地图 sheet.png"),
                         {"status": "ok", "arg": "地图 sheet.png"})

    def test_real_empty_success_output_includes_stderr_and_command(self):
        script = "import sys; sys.stderr.buffer.write(b'asset-cli-json-empty-fixture\\r\\n')"
        with self.assertRaises(ValueError) as caught:
            checker.run_json(Path(sys.executable), "-B", "-c", script)
        message = str(caught.exception)
        self.assertIn("invalid UTF-8 JSON report", message)
        self.assertIn("exit code = 0, expected = 0", message)
        self.assertIn("stdout (0 bytes) = b''", message)
        self.assertIn("asset-cli-json-empty-fixture", message)
        self.assertIn(json.dumps([sys.executable, "-B", "-c", script]), message)

    def test_real_timeout_reports_partial_streams(self):
        script = (
            "import sys, time; print('asset-cli-json-timeout-fixture', flush=True); "
            "print('partial stderr', file=sys.stderr, flush=True); time.sleep(30)"
        )
        with self.assertRaises(ValueError) as caught:
            checker.run_json(Path(sys.executable), "-B", "-c", script, timeout=5)
        message = str(caught.exception)
        self.assertIn("timed out after 5 seconds", message)
        self.assertIn("asset-cli-json-timeout-fixture", message)
        self.assertIn("partial stderr", message)

    def test_both_cli_checks_print_evidence_and_remove_temporary_files_on_failure(self):
        with tempfile.TemporaryDirectory(prefix="tina-asset-cli-json-tests-") as directory:
            root = Path(directory)
            environment = dict(os.environ, TMP=directory, TEMP=directory, TMPDIR=directory)
            for name in ("check_assetc_bc1_import.py", "check_assetc_texture_batch.py"):
                with self.subTest(script=name):
                    result = subprocess.run(
                        [sys.executable, "-B", str(Path(__file__).with_name(name)),
                         "--assetc", sys.executable, "--validator", sys.executable],
                        stdin=subprocess.DEVNULL, capture_output=True, env=environment, timeout=30, check=False,
                    )
                    self.assertEqual(result.returncode, 1, result.stderr)
                    self.assertEqual(result.stdout, b"")
                    self.assertIn(b"command =", result.stderr)
                    self.assertIn(b"exit code = 2, expected = 0", result.stderr)
                    self.assertIn(b"stdout (0 bytes) = b''", result.stderr)
                    self.assertIn(b"stderr (", result.stderr)
                    self.assertNotIn(b"Traceback", result.stderr)
                    self.assertEqual(list(root.iterdir()), [])
        self.assertFalse(root.exists())


if __name__ == "__main__":
    unittest.main()
