"""Versioned release notes shared by GitHub, Google Play and App Store Connect."""
import json
from pathlib import Path

VERSION = "1.0.58"
DATA = json.loads((Path(__file__).resolve().parent.parent / "releases" / f"{VERSION}.json").read_text(encoding="utf-8"))
assert DATA["version"] == VERSION


def store_notes(locale):
    if locale in ("zh-CN", "zh-Hans"):
        language = "zh-Hans"
    elif locale in ("zh-TW", "zh-HK", "zh-Hant"):
        language = "zh-Hant"
    else:
        language = locale.split("-")[0]
        language = {"iw": "he", "nb": "no"}.get(language, language)
    return f"miu v{VERSION}\n{DATA['languages'][language]['common']}"
