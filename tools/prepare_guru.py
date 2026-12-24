#!/usr/bin/env python3
"""Build input for hbmod. Only the P600 voice and read-only preset bank go into the module."""
from hashlib import sha256
from pathlib import Path
import shutil
import sys

ROOT = Path(__file__).resolve().parents[1]
DOCK = "2358f4f54eb515f7dc9096b0ee8c732c1b96ac8e"
GURU = "543ce3ab40288a94181e0e2589fb96954d56226a"
FILES = {"eng_p600.c": "4971370017ff0682e5146d4e3ad005e25d8992d75871e404982e245d29efee35",
         "p600_bank.h": "9e67cf1f764b13800cfcca708e38c566373ba5942960246055182d8bc763d005"}


def prepare(guru, dock):
    src = guru / "firmware/firmware/src"
    out = dock / "modules/guru600"
    for name, digest in FILES.items():
        if sha256((src / name).read_bytes()).hexdigest() != digest:
            raise SystemExit(f"Unexpected {name}. Need MarcGoudy/guru-600 at {GURU}")
    out.mkdir(exist_ok=True)
    for name in ("module.cfg", "guru600.c"):
        shutil.copyfile(ROOT / "modules/guru600" / name, out / name)
    shutil.copyfile(src / "p600_bank.h", out / "p600_bank.h")
    # Stop before standalone SysEx, flash storage and editor code. Adapt the
    # original preset loader to the factory table. No imports or bank writes.
    code = (src / "eng_p600.c").read_text()
    voice = code[:code.index('#include "p600_sci.h"')]
    before = code[code.index("    p[P6_FATK] = x->"):code.index("    if (at >= 0) {", code.index("static void p600_preset("))]
    after = code[code.index("    p[P_LRATE] = x->lfo[0];", code.index("static void p600_preset(")):code.index("static engine_t ENG_P600 = {")]
    (out / "p600_voice.inc").write_text(voice + """
/* NEXUS adaptation of Marc Massé's Guru-600 v1.9.0. Factory data only. */
static void factory_ext(int16_t *p, unsigned index)
{
    const p600_ext_t *x = &P600_EXT[index];
""" + before + after)


if __name__ == "__main__":
    prepare(Path(sys.argv[1]), Path(sys.argv[2]))
