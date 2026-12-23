Import("env")
import os

build_number = os.environ.get("GITHUB_RUN_NUMBER", "0")
try:
    value = int(build_number)
except ValueError:
    value = 0
env.Append(CPPDEFINES=[("NEXUS_BUILD_NUMBER", value)])

# Generate a read-only array from the pinned, locally bundled module.
from pathlib import Path
import hashlib
root = Path(env.subst("$PROJECT_DIR"))
duo = (root / "../../assets/nexus-os/modules/NEXUS-DUO-v1.dock").read_bytes()
if hashlib.sha256(duo).hexdigest() != "f9f79b3883015dfba1c0288b86745292c7dcfdbead6b76dbab9382c225d5d250":
    raise ValueError("Unexpected NEXUS DUO module")
generated = Path(env.subst("$BUILD_DIR")) / "duo"
generated.mkdir(parents=True, exist_ok=True)
rows = [",".join(map(str, duo[i:i+32])) for i in range(0,len(duo),32)]
(generated / "nexus_duo.h").write_text(
    "#pragma once\nstatic const unsigned char nexusDuo[] = {\n" +
    ",\n".join(rows) + "\n};\n")
env.Append(CPPPATH=[str(generated)])
