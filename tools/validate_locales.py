"""Validate Kerosene locale files. Written by xuanwoa (https://github.com/xuanwoa), pull request #15.

Usage: python tools/validate_locales.py [locale-directory]
"""
from pathlib import Path
import re
import sys

# A literal percent followed by a word beginning with a conversion letter (for example
# "100% is") is not a printf placeholder. The source uses the common numeric flags, so
# omitting the space flag also avoids treating that prose as "% i".
FORMAT = re.compile(r"%(?:%|[-+#0]*\d*(?:\.\d+)?(?:ll|l|z)?[diuoxXfFeEgGcs])")


def read(path: Path):
    values = {}
    duplicates = []
    for line_no, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith(("#", ";", "[")):
            continue
        if "=" not in raw:
            continue
        key, value = raw.split("=", 1)
        key = key.strip()
        if key in values:
            duplicates.append((key, line_no))
        values[key] = value
    return values, duplicates


def main() -> int:
    folder = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).parents[1] / "data" / "locales"
    english, en_dupes = read(folder / "en-US.ini")
    errors = [f"duplicate English key: {key} (line {line})" for key, line in en_dupes]
    # Every locale file beside en-US.ini (0.11.0: zh-CN, fr-FR, de-DE, es-MX, pt-BR, ru-RU, tr-TR).
    for name in sorted(p.name for p in folder.glob("*.ini") if p.name != "en-US.ini"):
        values, duplicates = read(folder / name)
        unknown = [key for key in values if key not in english]
        if unknown:
            print(f"note: {name}: {len(unknown)} key(s) not in en-US.ini (no longer used, or a %-free text added "
                  f"without its English key), e.g. {unknown[0]}")
        errors.extend(f"duplicate {name} key: {key} (line {line})" for key, line in duplicates)
        for key, source in english.items():
            if not key.startswith("text.") or key not in values:
                continue
            if FORMAT.findall(source) != FORMAT.findall(values[key]):
                errors.append(f"format mismatch in {name}: {source!r} -> {values[key]!r}")
    if errors:
        for error in errors:
            print(error, file=sys.stderr)
        return 1
    print(f"OK: {len(english)} English keys; locale files have valid format placeholders")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
