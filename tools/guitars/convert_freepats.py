"""Builds the compact guitar and bass sample banks for JamFoundry.

usage: convert_freepats.py <FSBS direct SFZ folder> <Picked Bass YR SFZ folder> <output dir>

Sources (both CC0, FreePats project, http://freepats.zenvoid.org/):
  EGuitarFSBS-direct SFZ+FLAC-20220911  - dry DI recordings of an electric guitar
  PickedBassYR SFZ+FLAC-20190930        - a picked electric bass

Every sample starts one millisecond before its attack (the recordings have up
to 50 ms of lead-in), is cut after a few seconds with a fade-out and written
as 24-bit FLAC: the guitar goes into high-gain amp models, where the noise
floor of 16 bit would be heard. The SFZ keeps key range, pitch_keycenter,
velocity layer and round robin (lorand/hirand) - what the app's
GuitarSampler reads.

Needs numpy and soundfile.
"""
import pathlib
import re
import shutil
import sys

import numpy as np
import soundfile as sf

guitar_source, bass_source, out = (pathlib.Path(arg) for arg in sys.argv[1:4])

LEAD_IN = 0.001


def parse(sfz: pathlib.Path):
    """Regions with the opcodes of their group, in file order."""
    regions, shared, group, target = [], {}, {}, None
    for raw in sfz.read_text(encoding="utf-8").splitlines():
        line = raw.split("//")[0].strip()
        if not line:
            continue
        if line.startswith("<"):
            header = line[1:line.index(">")]
            line = line[line.index(">") + 1:].strip()
            if header == "global":
                target = shared = {}
            elif header == "group":
                target = group = dict(shared)
            else:
                target = dict(group or shared)
                regions.append(target)
        if target is None:
            continue
        # "sample=" may contain spaces; the other opcodes do not.
        for key, value in re.findall(r"(\w+)=((?:(?!\s+\w+=).)*)", line):
            target[key] = value.strip()
    return regions


def convert(sample: pathlib.Path, target: pathlib.Path, seconds: float):
    data, rate = sf.read(sample, dtype="float64", always_2d=True)
    data = data.mean(axis=1)
    peak = float(np.abs(data).max())
    onset = int(np.argmax(np.abs(data) > 0.03 * peak))
    data = data[max(0, onset - int(LEAD_IN * rate)):]
    data = data[:int(seconds * rate)]
    # Stop where the note has died away anyway.
    loud = np.nonzero(np.abs(data) > peak * 10.0 ** (-70.0 / 20.0))[0]
    if len(loud) > 0:
        data = data[:min(len(data), loud[-1] + int(0.05 * rate))]
    fade_in = int(0.0003 * rate)
    data[:fade_in] *= np.linspace(0.0, 1.0, fade_in)
    fade_out = min(len(data), int(0.8 * rate))
    data[-fade_out:] *= np.linspace(1.0, 0.0, fade_out) ** 2
    target.parent.mkdir(parents=True, exist_ok=True)
    sf.write(target, data / peak * 0.98, rate, format="FLAC", subtype="PCM_24")


def build(source: pathlib.Path, folder: str, sfz_name: str, title: str, seconds: float):
    sfz = next(source.glob("*.sfz"))
    target = out / folder
    lines = [f"// {title}", "// Made with tools/guitars/convert_freepats.py from the FreePats sound bank (CC0).", ""]
    count = 0
    for region in parse(sfz):
        name = pathlib.PurePosixPath(region["sample"].replace("\\", "/")).name.replace("#", "s")
        convert(source / region["sample"], target / "Samples" / name, seconds)
        low = region.get("lokey", region.get("key"))
        high = region.get("hikey", region.get("key"))
        centre = region.get("pitch_keycenter", region.get("key"))
        opcodes = [f"lokey={low}", f"hikey={high}", f"pitch_keycenter={centre}"]
        for key in ("lovel", "hivel", "lorand", "hirand"):
            if key in region:
                opcodes.append(f"{key}={region[key]}")
        lines.append("<region> " + " ".join(opcodes) + f" sample=Samples/{name}")
        count += 1
    (target / sfz_name).write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    shutil.copyfile(source / "LICENSE.txt", target / "LICENSE.txt")
    size = sum(f.stat().st_size for f in (target / "Samples").iterdir())
    print(f"{folder}: {count} regions, {size / 1048576:.1f} MiB")


build(guitar_source, "FSBS-Direct", "FSBS_Direct.sfz", "Electric guitar, dry DI (FreePats EGuitar FSBS direct, bridge pickup)", 6.0)
build(bass_source, "Picked-Bass-YR", "Picked_Bass_YR.sfz", "Picked electric bass (FreePats Bass Guitar YR)", 4.0)
