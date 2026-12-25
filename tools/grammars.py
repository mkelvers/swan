"""Fetches the pinned sources in languages.toml, and lists the languages for Swan.

Usage: python3 grammars.py fetch <folder for sources> <"tree-sitter" or a language>
       python3 grammars.py list <language>...

"fetch" prints the folder with the source, and only downloads it if it isn't there yet.
"""

import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import tomllib

root = pathlib.Path(__file__).resolve().parent.parent
pins = tomllib.loads((root / "languages.toml").read_text(encoding="utf-8"))


def git(folder, *arguments):
    # Inside a git hook, GIT_DIR and friends would point these commands at Swan.
    environment = {key: value for key, value in os.environ.items() if not key.startswith("GIT_")}
    subprocess.run(["git", "-C", folder, *arguments], env=environment, stdout=sys.stderr, check=True)


def fetch(sources, name):
    pin = pins["tree-sitter"] if name == "tree-sitter" else pins["language"][name]["grammar"]
    url, revision = pin["git"], pin["rev"]

    # Git checks what it downloads against a full hash. A branch or tag could move.
    if not re.fullmatch("[0-9a-f]{40}", revision):
        sys.exit(f"languages.toml: {name} needs a full commit hash, not {revision!r}")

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


def list_languages(names):
    rows = []

    for name in names:
        patterns = pins["language"][name]["files"]

        if not all(re.fullmatch(r"\*\.[\w.]+", pattern) for pattern in patterns):
            sys.exit(f"languages.toml: {name} may only have files like *.c, not {patterns}")

        endings = ", ".join(f'"{pattern[1:]}"' for pattern in patterns)
        unpaired = json.dumps(pins["language"][name].get("unpaired", ""))
        templates = "true" if pins["language"][name].get("template_strings") else "false"
        rows.append(
            f"    {{(const char *const[]){{{endings}, NULL}}, {unpaired}, {templates}, tree_sitter_{name}, {name}_rules, NULL}},"
        )
        print(f"const struct TSLanguage *tree_sitter_{name}(void);")
        rules = (root / "src/syntax/queries" / f"{name}.scm").read_text(encoding="utf-8")
        print(f"static const char {name}_rules[] =", *(f"    {json.dumps(line)}" for line in rules.splitlines(True)), sep="\n")
        print("    ;")

    print("static Language languages[] = {", *rows, "};", sep="\n")


match sys.argv[1:]:
    case ["fetch", sources, name]:
        fetch(pathlib.Path(sources), name)
    case ["list", *names] if names:
        list_languages(names)
    case _:
        sys.exit(__doc__)
