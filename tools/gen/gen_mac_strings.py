"""Build the eight macOS string tables from Mica's GUI X-macro rows."""
import argparse
import ast
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LANGUAGES = ("zh-Hans", "zh-Hant", "en", "ja", "ko", "fr", "de", "es")
USAGE = {
    "NSMicrophoneUsageDescription": "MAC_PLIST_MIC_USAGE",
    "NSLocalNetworkUsageDescription": "MAC_PLIST_LOCAL_NET_USAGE",
}
CONDITIONS = {
    "defined(CONSOLE)": False,
    "defined(SETUP)": False,
    "!defined(SETUP)&&!defined(CONSOLE)": True,
}
COMMENT_OR_STRING = re.compile(r'"(?:\\.|[^"\\])*"|/\*.*?\*/|//[^\n]*', re.S)
FORMAT = re.compile(r"%%|%[-+0#]*\d*(?:\.\d+)?(?:hh|ll|[hlztjL])?[diuoxXfFeEgGaAcsp@]")


def gui_source(text):
    source = COMMENT_OR_STRING.sub(lambda m: m[0] if m[0].startswith('"') else " ", text)
    active = True
    stack = []
    for line in source.splitlines():
        if not line.lstrip().startswith("#"):
            if active:
                yield line
            continue
        directive, *args = line.lstrip()[1:].split()
        condition = "".join(args)
        if directive == "ifndef" and condition == "SETUP":
            stack.append((active, True))
            continue
        if directive == "if" and condition in CONDITIONS:
            matched = CONDITIONS[condition]
            stack.append((active, matched))
            active = active and matched
            continue
        if stack and directive == "elif" and condition in CONDITIONS:
            parent, matched = stack[-1]
            active = parent and not matched and CONDITIONS[condition]
            stack[-1] = (parent, matched or CONDITIONS[condition])
            continue
        if stack and directive == "else":
            parent, matched = stack[-1]
            active = parent and not matched
            stack[-1] = (parent, True)
            continue
        if stack and directive == "endif":
            active, _ = stack.pop()
            continue
        raise ValueError(f"Unexpected directive: {line}")
    if stack:
        raise ValueError("Missing #endif in lang_text.h")


def shared_rows():
    header = ROOT / "src/core/lang_text.h"
    # Python's parser joins adjacent string literals inside X(...) and decodes escapes.
    source = "\n".join(gui_source(header.read_text(encoding="utf-8")))
    for statement in ast.parse(source, filename=str(header)).body:
        if not isinstance(statement, ast.Expr) or not isinstance(statement.value, ast.Call):
            raise ValueError(f"Expected X(...) at GUI line {statement.lineno}")
        call = statement.value
        if (not isinstance(call.func, ast.Name) or call.func.id != "X" or call.keywords
                or not call.args or not isinstance(call.args[0], ast.Name)):
            raise ValueError(f"Invalid X row at GUI line {statement.lineno}")
        yield call.args[0].id, [ast.literal_eval(arg) for arg in call.args[1:]]


def read_tables():
    mac = ROOT / "mac/Mica/Resources/mac_strings.json"
    entries = json.loads(mac.read_text(encoding="utf-8"), object_pairs_hook=list)
    tables = {}
    for key, row in [*shared_rows(), *entries]:
        if key in tables:
            raise ValueError(f"{key}: duplicate key")
        if not isinstance(row, list) or len(row) != len(LANGUAGES):
            raise ValueError(f"{key}: expected eight languages")
        values = []
        signatures = []
        for language, value in zip(LANGUAGES, row):
            if not isinstance(value, str) or not value.strip():
                raise ValueError(f"{key}: missing {language} translation")
            tokens = FORMAT.findall(value)
            if "%" in FORMAT.sub("", value):
                raise ValueError(f"{key}: unsupported format in {language}")
            if signatures and tokens != signatures[0]:
                raise ValueError(f"{key}: {language} placeholders {tokens} != {signatures[0]}")
            signatures.append(tokens)
            values.append(FORMAT.sub(lambda m: "%@" if m[0] == "%s" else m[0], value))
        tables[key] = values
    return tables


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--check", action="store_true")
    mode.add_argument("--out", type=Path)
    args = parser.parse_args()
    tables = read_tables()
    if not set(USAGE.values()).issubset(tables):
        raise ValueError("Missing localized privacy descriptions")
    if args.out:
        for index, language in enumerate(LANGUAGES):
            folder = args.out / f"{language}.lproj"
            folder.mkdir(parents=True, exist_ok=True)
            with (folder / "Localizable.strings").open("w", encoding="utf-8") as output:
                for key, row in tables.items():
                    output.write(f'"{key}" = {json.dumps(row[index], ensure_ascii=False)};\n')
            with (folder / "InfoPlist.strings").open("w", encoding="utf-8") as output:
                for key, source in USAGE.items():
                    output.write(f'"{key}" = {json.dumps(tables[source][index], ensure_ascii=False)};\n')
    print(f"Mac strings OK: {len(tables)} keys x {len(LANGUAGES)} languages")


if __name__ == "__main__":
    try:
        main()
    except (OSError, SyntaxError, ValueError) as error:
        sys.exit(str(error))
