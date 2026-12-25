"""Prints the folder with a pinned source, fetching it first if it isn't there yet.

Usage: python3 grammars.py <folder for sources> <"tree-sitter" or a language>
"""

import os
import pathlib
import re
import subprocess
import sys
import tempfile
import tomllib

sources, name = pathlib.Path(sys.argv[1]), sys.argv[2]
pins = tomllib.loads(pathlib.Path(__file__).parent.with_name("languages.toml").read_text(encoding="utf-8"))
pin = pins["tree-sitter"] if name == "tree-sitter" else pins["language"][name]["grammar"]
url, revision = pin["git"], pin["rev"]

# Git checks what it downloads against a full hash. A branch or tag could move.
if not re.fullmatch("[0-9a-f]{40}", revision):
    sys.exit(f"languages.toml: {name} needs a full commit hash, not {revision!r}")

# Inside a git hook, GIT_DIR and friends would point these commands at Swan.
environment = {key: value for key, value in os.environ.items() if not key.startswith("GIT_")}


def git(folder, *arguments):
    subprocess.run(["git", "-C", folder, *arguments], env=environment, stdout=sys.stderr, check=True)


checkout = sources / f"{url.rstrip('/').rsplit('/', 1)[-1]}-{revision}"

if not checkout.exists():
    print(f"fetching {url} at {revision}", file=sys.stderr)
    sources.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(dir=sources) as temporary:
        fetched = pathlib.Path(temporary, "fetched")
        fetched.mkdir()

        try:
            git(fetched, "init", "--quiet")
            git(fetched, "fetch", "--quiet", "--depth=1", url, revision)
            git(fetched, "checkout", "--quiet", "--detach", revision)
        except subprocess.CalledProcessError:
            sys.exit(f"could not fetch {name} from {url}")

        try:
            fetched.rename(checkout)
        except OSError:
            # TypeScript and TSX share a source, so make -j may fetch it twice at once.
            if not checkout.exists():
                raise

print((checkout / pin.get("path", "")).as_posix())
