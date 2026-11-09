# Copyright (C) 2026 Rodrigo Jose Hernandez Cordoba
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""Opt-in Python/Qt palette automation with real widgets and engine captures."""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import time

if sys.platform.startswith("linux"):
    os.environ.setdefault("QT_QPA_PLATFORM", "xcb")

from PIL import Image, ImageChops, ImageStat
from PySide6 import QtCore, QtTest


def wait_until(predicate, description: str, timeout: float = 30.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = predicate()
        if result:
            return result
        QtTest.QTest.qWait(100)
    raise RuntimeError(f"Timed out waiting for {description}")


def capture(creator, output: Path, label: str, palette: str | None = None):
    temporary = output / "capture-request.tmp"
    request = {"label": label}
    if palette is not None:
        request["palette"] = palette
    temporary.write_text(json.dumps(request), encoding="utf-8")
    temporary.replace(output / "capture-request.json")

    def completed():
        if creator.poll() is not None:
            raise RuntimeError(f"Creator exited during capture with code {creator.returncode}")
        return (output / f"{label}-ready.json").is_file()

    wait_until(completed, f"native engine capture {label}")
    with Image.open(output / f"{label}-preview.png") as preview:
        sample = preview.convert("RGB")
        if max(ImageStat.Stat(sample).stddev) < 4:
            raise RuntimeError("Native engine capture is blank")
    state = json.loads((output / f"{label}-ready.json").read_text(encoding="utf-8"))
    if palette is not None and state["palette"] != palette:
        raise RuntimeError(f"Qt selector chose {state['palette']!r}, expected {palette!r}")
    return state


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, default=Path("gcc64/bin/charactercreator"))
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--renderer", default="OpenGL")
    parser.add_argument("--preset")
    parser.add_argument("--package", action="append", type=Path, default=[])
    parser.add_argument("--palette", action="append")
    parser.add_argument("--observe-only", action="store_true")
    arguments = parser.parse_args()
    if arguments.output.exists() and any(arguments.output.iterdir()):
        raise RuntimeError("Native GUI test output must be an empty directory")
    arguments.output.mkdir(parents=True, exist_ok=True)
    _qt_application = QtCore.QCoreApplication([])
    environment = os.environ.copy()
    command = [str(arguments.executable.resolve()), "--renderer", arguments.renderer,
               "--capture-requests", str(arguments.output.resolve())]
    if arguments.preset is not None or not arguments.package:
        command.extend(["--preset", arguments.preset or "Fantasy Knights 05"])
    for package in arguments.package:
        command.extend(["--package", str(package.resolve())])
    with (arguments.output / "creator.log").open("wb") as log:
        creator = subprocess.Popen(
            command,
            env=environment, stdout=log, stderr=subprocess.STDOUT,
        )
        try:
            wait_until((arguments.output / "bridge-ready.json").is_file, "native Qt test bridge")
            previous_state = capture(creator, arguments.output, "initial")
            choices = arguments.palette or ["Human - Dark Brown", "Materials 02", "Apocalypse Outlaws 02"]
            report = {"process_id": creator.pid, "palettes": []}
            previous = arguments.output / "initial-preview.png"
            for index, name in enumerate(choices):
                label = f"palette-{index + 1}"
                state = capture(creator, arguments.output, label, name)
                current = arguments.output / f"{label}-preview.png"
                before_colors = {(entry["u"], entry["v"]): entry["rgb"] for entry in previous_state["colors"]}
                after_colors = {(entry["u"], entry["v"]): entry["rgb"] for entry in state["colors"]}
                removed = sorted(before_colors.keys() - after_colors.keys())
                preset_slots = {tuple(coordinate) for coordinate in state["preset_slots"]}
                unrelated = [coordinate for coordinate, value in before_colors.items()
                             if coordinate not in preset_slots and after_colors.get(coordinate) != value]
                changed_slots = sum(before_colors.get(coordinate) != value for coordinate, value in after_colors.items())
                if removed and not arguments.observe_only:
                    raise AssertionError(f"Applying {name!r} erased {len(removed)} previously assigned palette slots")
                if unrelated and not arguments.observe_only:
                    raise AssertionError(f"Applying {name!r} changed {len(unrelated)} unrelated palette slots")
                with Image.open(previous) as first, Image.open(current) as second:
                    difference = ImageStat.Stat(ImageChops.difference(first.convert("RGB"), second.convert("RGB")))
                    change = max(difference.mean)
                    report["palettes"].append({"name": name, "assigned_slots": len(after_colors),
                                               "erased_slots": len(removed), "unrelated_changed_slots": len(unrelated),
                                               "changed_slots": changed_slots,
                                               "maximum_channel_mean_change": change})
                previous = current
                previous_state = state
            if not arguments.observe_only and not any(entry["maximum_channel_mean_change"] > 0 for entry in report["palettes"]):
                raise AssertionError("The palette sequence made no visible changes to the rendered character")
            (arguments.output / "report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
            print(json.dumps(report, indent=2))
            return 0
        finally:
            if creator.poll() is None:
                creator.terminate()
                try:
                    creator.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    creator.kill()
                    creator.wait(timeout=10)


if __name__ == "__main__":
    raise SystemExit(main())