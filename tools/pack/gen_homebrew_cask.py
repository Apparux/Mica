"""Render the arm64 Cask from the repository version and the packaged DMG."""
import argparse
import hashlib
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DMG = "Mica-macOS-arm64.dmg"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dmg", type=Path, default=ROOT / "build/mac" / DMG)
    parser.add_argument("--out", type=Path, default=ROOT / "build/mac/mica.rb")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    header = (ROOT / "src/core/common.h").read_text(encoding="utf-8")
    version = re.search(r'^#define MICA_VERSION L"(\d+\.\d+\.\d+)"', header, re.M)
    if not version or args.dmg.name != DMG or not args.dmg.stat().st_size:
        parser.error("expected MICA_VERSION and a nonempty " + DMG)
    version = version[1]
    sha = hashlib.sha256(args.dmg.read_bytes()).hexdigest()
    template = (ROOT / "mac/packaging/mica.rb.tmpl").read_text(encoding="utf-8")
    body = template.replace("@VERSION@", version).replace("@SHA256@", sha)
    if args.check:
        required = [
            'cask "mica" do', f'version "{version}"', f'sha256 "{sha}"',
            'url "https://github.com/dark-hxx/Mica/releases/download/v#{version}/' + DMG + '"',
            'depends_on arch: :arm64', 'depends_on macos: ">= :sonoma"', 'app "Mica.app"',
            'binary "#{appdir}/Mica.app/Contents/MacOS/Mica", target: "mica"',
            "zap trash: [", "~/Library/Preferences/io.github.dark-hxx.Mica.plist",
            "~/Library/Application Support/io.github.dark-hxx.Mica",
        ]
        if "@" in body or "{{" in body or any(body.count(field) != 1 for field in required):
            parser.error("invalid or unexpanded Cask fields")
        subprocess.run(["/usr/bin/ruby", "-c"], input=body, text=True, check=True)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(body, encoding="utf-8")
    print(f"Cask {args.out} version={version} sha256={sha} check={args.check}")


if __name__ == "__main__":
    main()
