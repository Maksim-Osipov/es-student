"""Package tracked sources and a freshly built UF2 without adding binaries to Git."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
BINARIES = {"311-adc": "311_adc.uf2", "321-audio-recorder": "321_audio_recorder.uf2",
            "331-uart": "331_uart.uf2"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--project", choices=tuple(BINARIES), default="311-adc")
    args = parser.parse_args()
    project = args.project
    binary = BINARIES[project]
    firmware = ROOT / project / "build" / binary
    if not firmware.is_file():
        parser.error("Build " + project + " first: missing " + str(firmware))
    paths = subprocess.check_output(["git", "ls-files", "-z"], cwd=ROOT).decode("utf-8").split("\0")
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(args.output, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for name in paths:
            if name and (ROOT / name).is_file():
                archive.write(ROOT / name, name)
        archive.write(firmware, project + "/firmware/" + binary)
        digest = hashlib.sha256(firmware.read_bytes()).hexdigest()
        archive.writestr(project + "/firmware/SHA256SUMS", digest + "  " + binary + "\n")
        archive.writestr("PACKAGE.txt", "Source revision: " + revision + "\n"
                         "Ready firmware: " + project + "/firmware/" + binary + "\n"
                         "Instructions: " + project + "/README.md\n"
                         "Initial example logs, datasets, plots and WAV files are SIMULATION; see source metadata.\n"
                         "Run the project's capture_all.py with a real board to replace the examples.\n")
    print(args.output.resolve())


if __name__ == "__main__":
    main()
