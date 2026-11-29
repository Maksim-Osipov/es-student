"""Package tracked sources and freshly built UF2 files without adding binaries to Git."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
BINARIES = {
    "311-adc": ("311_adc.uf2",),
    "321-audio-recorder": ("321_audio_recorder.uf2",),
    "331-uart": ("331_uart.uf2",),
    "411-i2c-spi": ("normal/411_i2c_spi.uf2", "blink/411_core1_blink.uf2"),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--project", choices=tuple(BINARIES), default="311-adc")
    args = parser.parse_args()
    project = args.project
    firmware_paths = [ROOT / project / "build" / path for path in BINARIES[project]]
    for firmware in firmware_paths:
        if not firmware.is_file():
            parser.error("Build " + project + " first: missing " + str(firmware))
    paths = subprocess.check_output(["git", "ls-files", "-z"], cwd=ROOT).decode("utf-8").split("\0")
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(args.output, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for name in paths:
            if name and (ROOT / name).is_file():
                archive.write(ROOT / name, name)
        checksums = []
        firmware_entries = []
        for firmware in firmware_paths:
            entry = project + "/firmware/" + firmware.name
            archive.write(firmware, entry)
            digest = hashlib.sha256(firmware.read_bytes()).hexdigest()
            checksums.append(digest + "  " + firmware.name + "\n")
            firmware_entries.append("Ready firmware: " + entry + "\n")
        archive.writestr(project + "/firmware/SHA256SUMS", "".join(checksums))
        archive.writestr("PACKAGE.txt", "Source revision: " + revision + "\n"
                         + "".join(firmware_entries)
                         + "Instructions: " + project + "/README.md\n"
                         "Initial example logs, datasets, plots and WAV files are SIMULATION; see source metadata.\n"
                         "Run the project's capture_all.py with a real board to replace the examples.\n")
    print(args.output.resolve())


if __name__ == "__main__":
    main()
