"""Parse every generated SVG/MathML document and reject non-finite coordinates."""
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

root = Path(sys.argv[1])
files = sorted(root.glob("*.svg")) + sorted(root.glob("*.xml"))
if len(files) != 41:
    raise SystemExit(f"Expected 33 diagram SVGs and 8 MathML documents, found {len(files)}")
nonfinite = re.compile(r"(?<![A-Za-z])(?:[-+]?inf(?:inity)?|nan)(?![A-Za-z])", re.I)
for path in files:
    node = ET.parse(path).getroot()
    expected = "svg" if path.suffix == ".svg" else "math"
    if node.tag.rsplit("}", 1)[-1] != expected:
        raise SystemExit(f"{path}: expected {expected} root, found {node.tag}")
    for element in node.iter():
        for key, value in element.attrib.items():
            if key in {"x", "y", "x1", "x2", "y1", "y2", "cx", "cy", "r", "rx", "ry",
                       "width", "height", "viewBox", "d", "points", "transform", "stroke-width"}:
                if nonfinite.search(value):
                    raise SystemExit(f"{path}: non-finite {key}={value}")
print(f"Validated XML and finite geometry in {len(files)} SVG/MathML documents")
