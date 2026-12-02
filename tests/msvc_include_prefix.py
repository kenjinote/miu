"""Read MSVC's actual include prefix without the console-codepage ambiguity.

CMake versions that decode UTF-8 compiler output as the Japanese ANSI codepage
can generate a mojibake Ninja prefix and silently miss header dependencies.
"""
from pathlib import Path
import re
import subprocess
import sys

compiler, probe_path = sys.argv[1:]
probe = Path(probe_path)
probe.write_text("#include <stddef.h>\n", encoding="ascii")
result = subprocess.run(
    [compiler, "/nologo", "/showIncludes", "/utf-8", "/Zs", str(probe)],
    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=True,
)
try:
    output = result.stdout.decode("utf-8")
except UnicodeDecodeError:
    output = result.stdout.decode("mbcs")
for line in output.splitlines():
    if "stddef.h" in line:
        match = re.match(r"^(.*?:\s*)[A-Za-z]:[\\/]", line)
        if match:
            sys.stdout.buffer.write(match.group(1).encode("utf-8"))
            break
else:
    raise SystemExit("Cannot determine MSVC /showIncludes prefix: " + output)
