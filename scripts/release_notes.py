"""Versioned release notes shared by GitHub and all three app stores."""
import json
from pathlib import Path

VERSION = "1.0.58"
DATA = json.loads((Path(__file__).resolve().parent.parent / "releases" / f"{VERSION}.json").read_text(encoding="utf-8"))
assert DATA["version"] == VERSION


def store_notes(locale, include_windows=False):
    locale = locale.lower()
    if locale in ("zh-cn", "zh-hans"):
        language = "zh-Hans"
    elif locale in ("zh-tw", "zh-hk", "zh-hant"):
        language = "zh-Hant"
    else:
        language = locale.split("-")[0]
        language = {"iw": "he", "nb": "no"}.get(language, language)
    notes = DATA['languages'][language]
    text = f"miu v{VERSION}\n{notes['common']}"
    if include_windows:
        text += "\n" + notes['windows']
    return text
