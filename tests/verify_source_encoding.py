"""Reject accidental UTF-8 conversion or damaged UTF-16 in the Windows source."""
from pathlib import Path
import sys

data = Path(sys.argv[1]).read_bytes()
if not data.startswith(b"\xff\xfe"):
    raise SystemExit("Source.cpp must retain its UTF-16LE BOM")
text = data[2:].decode("utf-16-le", errors="strict")
if "\x00" in text or "\ufffd" in text:
    raise SystemExit("Source.cpp contains NUL or replacement characters")
print("Source.cpp: valid UTF-16LE with BOM")
