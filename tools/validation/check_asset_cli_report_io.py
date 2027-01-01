"""Check asset CLI report delivery with pipes, files and unusable stdout handles."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile

from check_assetc_texture_batch import expect, run_json, snapshot, write_png


def require_failed_report(command, sink, read_only_path):
    if sink == "read-only-file":
        with read_only_path.open("rb") as output:
            result = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=output,
                                    stderr=subprocess.PIPE, timeout=30, check=False)
    else:
        # This branch runs only on Windows. No reader exists before the child starts.
        reader, writer = os.pipe()
        os.close(reader)
        try:
            result = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=writer,
                                    stderr=subprocess.PIPE, timeout=30, check=False)
        finally:
            os.close(writer)
    print(json.dumps({"sink": sink, "command": command, "exitCode": result.returncode,
                      "stderr": repr(result.stderr)}, ensure_ascii=True), flush=True)
    expect(result.returncode, 1, f"{Path(command[0]).name} {sink} report failure exit")
    diagnostic = f"{Path(command[0]).stem} could not write a complete JSON report to stdout".encode()
    expect(diagnostic in result.stderr, True, f"{sink} report failure diagnostic")


def run_check(assetc, validator, work):
    source = work / "source"
    source.mkdir()
    png = source / "pixels.png"
    write_png(png, 4, 4, (120, 180, 240, 255))
    pipeline_root, state = work / "pipeline", work / "import.tmeta"
    pipeline_command = [str(assetc), "--out", str(pipeline_root), "--source-root", str(source),
                        "--import-state", str(state), "--texture", str(png), "--texture-mips", "off"]
    expect(run_json(*pipeline_command)["cookMode"], "full-recook", "pipeline baseline")
    baseline = snapshot(pipeline_root, state)
    expect(run_json(validator, "--root", pipeline_root, "--typed-payloads")["entries"], 1,
           "normal stdout pipe")

    # A real file checks the explicit flush on the ordinary success path.
    report_file = work / "report.json"
    with report_file.open("wb") as output:
        result = subprocess.run([str(validator), "--root", str(pipeline_root)],
                                stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.PIPE,
                                timeout=30, check=False)
    expect(result.returncode, 0, "normal stdout file exit")
    expect(json.loads(report_file.read_bytes().decode("utf-8"))["status"], "ok", "normal stdout file")

    read_only_path = work / "read-only.txt"
    original = b"stdout must not modify this file\n"
    read_only_path.write_bytes(original)
    sinks = ["read-only-file"]
    if os.name == "nt":
        sinks.append("broken-pipe")
    failures = []
    for sink in sinks:
        cooked_root = work / f"committed-{sink}"
        commands = [
            [str(assetc), "--out", str(cooked_root)],
            pipeline_command,
            [str(validator), "--root", str(pipeline_root)],
            [str(assetc), "--out", str(work / f"failed-{sink}"), "--source-root", str(source),
             "--texture", str(source / "missing.png")],
            [str(validator), "--root", str(work / "missing-catalog")],
        ]
        for command in commands:
            try:
                require_failed_report(command, sink, read_only_path)
            except ValueError as error:
                failures.append(str(error))
        expect(read_only_path.read_bytes(), original, "read-only output file unchanged")
        expect(snapshot(pipeline_root, state), baseline, "clean reuse leaves package/state unchanged")
        # Reporting happens after publication. An output error does not roll back a successful cook.
        expect(run_json(validator, "--root", cooked_root, "--typed-payloads")["entries"], 2,
               "committed package remains valid after report failure")
        expect((work / f"failed-{sink}" / "catalog.pck").exists(), False,
               "failed cook publishes no catalog")
    if failures:
        raise ValueError(f"{len(failures)} output cases failed\n" + "\n".join(failures))
    return len(sinks) * 5


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assetc", type=Path, required=True)
    parser.add_argument("--validator", type=Path, required=True)
    args = parser.parse_args()
    try:
        assetc, validator = args.assetc.resolve(strict=True), args.validator.resolve(strict=True)
        with tempfile.TemporaryDirectory(prefix="tina-asset-cli-report-io-") as directory:
            work = Path(directory)
            cases = run_check(assetc, validator, work)
            generated_bytes = sum(path.stat().st_size for path in work.rglob("*") if path.is_file())
        expect(work.exists(), False, "temporary directory removed")
    except (OSError, ValueError, KeyError, subprocess.TimeoutExpired) as error:
        parser.exit(1, f"asset CLI report I/O check failed: {error}\n")
    print(f"asset CLI report I/O check passed ({cases} rejected output cases, normal pipe/file,"
          f" publication and clean reuse). Temporary files {generated_bytes} -> 0 bytes")


if __name__ == "__main__":
    main()
