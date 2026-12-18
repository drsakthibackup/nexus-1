Import("env")
import os

build_number = os.environ.get("GITHUB_RUN_NUMBER", "0")
try:
    value = int(build_number)
except ValueError:
    value = 0
env.Append(CPPDEFINES=[("NEXUS_BUILD_NUMBER", value)])
