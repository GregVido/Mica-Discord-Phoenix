"""Write a Windhawk mod source referencing three already hosted previews."""

import argparse
from pathlib import Path
import re
from urllib.parse import urlsplit


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "mods" / "mica-discord-phoenix.wh.cpp"
PREVIEWS = {"Acrylic": "preview-acrylic.jpg", "Mica": "preview-mica.jpg",
            "Mica Alt": "preview-mica-alt.jpg"}


def embed(base_url, source):
    base_url = base_url.rstrip("/")
    url = urlsplit(base_url)
    if (url.scheme != "https" or url.netloc != "raw.githubusercontent.com"
            or url.query or url.fragment
            or not re.fullmatch(r"/[A-Za-z0-9_.%/-]+", url.path)
            or len(url.path.split("/")) < 5
            or any(part in {"", ".", ".."} for part in url.path[1:].split("/"))):
        raise ValueError("Use the raw.githubusercontent.com HTTPS directory URL of your previews.")
    gallery = "\n\n".join(
        f"![{label} backdrop in Phoenix with private data blurred]({base_url}/{filename})"
        for label, filename in PREVIEWS.items()
    )
    section = (r'(^\[preview-gallery-start\]: #[^\n]*)\n.*?'
               r'(^\[preview-gallery-end\]: #[^\n]*)')
    updated, count = re.subn(section, lambda m: f"{m[1]}\n\n{gallery}\n\n{m[2]}",
                             source, flags=re.DOTALL | re.MULTILINE)
    if count != 1:
        raise ValueError("The Windhawk source needs exactly one preview gallery.")
    return updated


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base_url", help="Public raw.githubusercontent.com directory URL")
    parser.add_argument("output", type=Path, help="Output .wh.cpp file")
    args = parser.parse_args()
    if args.output.resolve() == SOURCE.resolve():
        parser.error("Choose a separate output file.")
    try:
        updated = embed(args.base_url, SOURCE.read_text(encoding="utf-8"))
        args.output.parent.mkdir(parents=True, exist_ok=True)
        with args.output.open("x", encoding="utf-8") as output:
            output.write(updated)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
