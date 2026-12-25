"""Fetches a library that is pinned in libraries.toml.

Usage: python3 fetch.py <folder for sources> <library>

Prints the folder with the source, and only downloads it if it isn't there yet.
"""

import os
import pathlib
import re
import subprocess
import sys
import tempfile
import tomllib


def git(folder, *arguments):
    # Inside a git hook, GIT_DIR and friends would point these commands at Swan.
    environment = {key: value for key, value in os.environ.items() if not key.startswith("GIT_")}
    subprocess.run(["git", "-C", folder, *arguments], env=environment, stdout=sys.stderr, check=True)


def fetch(sources, name):
    pins = pathlib.Path(__file__).with_name("libraries.toml")
    pin = tomllib.loads(pins.read_text(encoding="utf-8"))[name]
    url, revision = pin["git"], pin["rev"]

    # Git checks what it downloads against a full hash. A branch or tag could move.
    if not re.fullmatch("[0-9a-f]{40}", revision):
        sys.exit(f"{pins}: {name} needs a full commit hash, not {revision!r}")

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
                # With make -j, two rules may fetch the same library at once.
                if not checkout.exists():
                    raise

    print(checkout.as_posix())


match sys.argv[1:]:
    case [sources, name]:
        fetch(pathlib.Path(sources), name)
    case _:
        sys.exit(__doc__)
