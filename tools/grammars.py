"""Fetches pinned sources, and translates the settings of a language for Swan.

Usage: python3 grammars.py fetch <folder for sources> <file with the pin>
       python3 grammars.py settings <language.toml>

"fetch" prints the folder with the source, and only downloads it if it isn't there yet.
"""

import os
import pathlib
import re
import subprocess
import sys
import tempfile
import tomllib

# The settings that Swan reads. The others are for the build, or for language servers later.
SETTINGS = ("files", "line_comments", "unpaired", "empty_strings", "code_in_strings")
OTHERS = ("grammar", "roots", "server", "servers")


def read(path):
    return tomllib.loads(path.read_text(encoding="utf-8"))


def git(folder, *arguments):
    # Inside a git hook, GIT_DIR and friends would point these commands at Swan.
    environment = {key: value for key, value in os.environ.items() if not key.startswith("GIT_")}
    subprocess.run(["git", "-C", folder, *arguments], env=environment, stdout=sys.stderr, check=True)


def fetch(sources, path):
    pin = read(path)
    pin = pin.get("grammar", pin)
    url, revision = pin["git"], pin["rev"]

    # Git checks what it downloads against a full hash. A branch or tag could move.
    if not re.fullmatch("[0-9a-f]{40}", revision):
        sys.exit(f"{path}: rev needs a full commit hash, not {revision!r}")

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
                sys.exit(f"could not fetch {url}")

            try:
                fetched.rename(checkout)
            except OSError:
                # TypeScript and TSX share a source, so make -j may fetch it twice at once.
                if not checkout.exists():
                    raise

    print((checkout / pin.get("path", "")).as_posix())


def settings(path):
    language = read(path)
    unknown = [name for name in language if name not in SETTINGS + OTHERS]

    if unknown:
        sys.exit(f"{path}: Swan has no setting called {unknown[0]!r}")

    lines = []

    for name in SETTINGS:
        values = language.get(name, [])

        if not isinstance(values, list) or not all(re.fullmatch(".+", str(value)) for value in values):
            sys.exit(f"{path}: {name} needs a list of texts, each on one line and not empty")

        lines += [f"{name} {value}" for value in values]

    return lines


match sys.argv[1:]:
    case ["fetch", sources, path]:
        fetch(pathlib.Path(sources), pathlib.Path(path))
    case ["settings", path]:
        print(*settings(pathlib.Path(path)), sep="\n")
    case _:
        sys.exit(__doc__)
