"""Report unfinished Qt translations and inconsistent placeholders."""
import argparse
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

TOKEN = re.compile(r"%L?(?:[1-9]\d*|n)|\{[a-zA-Z_]\w*\}")


def check(path):
    total = finished = 0
    errors = []
    for context in ET.parse(path).iterfind("context"):
        for message in context.iterfind("message"):
            translation = message.find("translation")
            state = translation.get("type") if translation is not None else "unfinished"
            if state in {"vanished", "obsolete"}:
                continue
            total += 1
            source = message.findtext("source", "")
            label = f"{context.findtext('name')} {message.findtext('comment', '')} {source}".strip()
            forms = []
            if translation is not None:
                if message.get("numerus") == "yes":
                    forms = [form.text or "" for form in translation.findall("numerusform")]
                else:
                    forms = [translation.text or ""]
            if state == "unfinished" or not forms or not all(form.strip() for form in forms):
                errors.append(f"unfinished: {label}")
            else:
                finished += 1
            expected = set(TOKEN.findall(source))
            for index, form in enumerate(forms, 1):
                actual = set(TOKEN.findall(form))
                if actual != expected:
                    errors.append(f"placeholders (form {index}): {label} "
                                  f"expected {sorted(expected)}, got {sorted(actual)}")
    print(f"{path}: {finished}/{total} ({finished / total if total else 0:.2%})")
    for error in errors:
        print(error)
    return bool(total) and not errors


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, nargs="+")
    sys.stdout.reconfigure(errors="backslashreplace")
    complete = True
    for file in parser.parse_args().files:
        try:
            complete &= check(file)
        except (ET.ParseError, OSError) as error:
            print(f"{file}: {error}")
            complete = False
    sys.exit(int(not complete))
