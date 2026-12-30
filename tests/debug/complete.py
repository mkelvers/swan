"""What swan-debug doesn't know of Swan, as far as the code alone can tell. This is a part of just test, so it has to be quick."""

import glob, os, re, sys

from session import RESOURCES

HERE = os.path.dirname(os.path.realpath(__file__))
REPOSITORY = os.path.dirname(os.path.dirname(HERE))
PROGRAM = glob.glob(HERE + "/*.[cm]") + glob.glob(HERE + "/details/*.c")
SUPERVISOR = glob.glob(HERE + "/*.py")


def names_in(pattern, *files):
    return {found for path in files for found in re.findall(pattern, open(path).read())}


KINDS = {name for name in names_in(r'"([a-z0-9_]+\.[a-z0-9_]+)"', *PROGRAM) if not name.endswith(".h")} | names_in(r'\badd\("([a-z0-9_]+\.[a-z0-9_]+)"', *SUPERVISOR)
INPUTS = names_in(r'strcmp\(name, "([a-z0-9_]+)"\)', HERE + "/inputs.m") - {"right"} | \
         {name for some in names_in(r'(?:what|\.get\("do"\)) (?:==|in) (.+):', HERE + "/session.py", HERE + "/debug.py") for name in re.findall(r'"([a-z0-9_]+)"', some.partition(" and ")[0])}
ANSWERS = names_in(r'strcmp\(what, "([a-z0-9_]+)"\)', *PROGRAM)
TOLD = {name.strip("`") for name in re.findall(r"`[a-z0-9_.]+`", open(REPOSITORY + "/docs/internals/debugging.md").read())}
TOLD |= {"answer." + name for name in TOLD}
# What nothing can show from outside, with the reason.
HIDDEN_STATE = {
    "editor/text/pieces.c next_random.state": "it only balances a tree, whose text is described",
    "editor/editor.c next_revision.revision": "every tab has the revision that it was given",
    "sidebar/tree.c next_version.version": "every tree has the version that it was given",
    "language/syntax/short_code.c parse_now.parser": "it keeps nothing of the code that it has parsed",
}


def missing(not_recorded):
    """What is missing, its name and why that matters."""
    modules = {os.path.relpath(path, REPOSITORY + "/src").replace("/", "_") for path in glob.glob(REPOSITORY + "/src/**/*.c", recursive=True)}
    details = {os.path.basename(path) for path in glob.glob(HERE + "/details/*.c")}
    line = re.search(r'^resources := "(.+)"', open(REPOSITORY + "/justfile").read(), re.M)
    resources = line.group(1).split() if line else []
    undocumented = "add a line about it to its table in docs/internals/debugging.md"
    unrecorded = "write seen_%s in tests/debug, which records the call and makes it. 'When Swan changes' in docs/internals/debugging.md says where and how"

    return [("platform function", name, unrecorded % name) for name in open(not_recorded).read().split()] + \
           [("details", name, "no module has this name, so rename or remove tests/debug/details/" + name) for name in sorted(details - modules)] + \
           [("justfile", "resources", "its line is gone or has another name, so correct tests/debug/complete.py, which looks for it") for _ in range(not line)] + \
           [("resource", name, "add it to RESOURCES in tests/debug/session.py") for name in resources if os.path.basename(name) not in RESOURCES] + \
           [("resource", name, "%s isn't there, so correct RESOURCES in tests/debug/session.py" % place) for name, place in RESOURCES.items() if not place.startswith("build/") and not os.path.exists(REPOSITORY + "/" + place)] + \
           [("event", name, undocumented) for name in sorted(KINDS - TOLD)] + \
           [("input", name, undocumented) for name in sorted((INPUTS | ANSWERS) - TOLD)]


def hidden_state(hidden):
    """The same for variables inside functions."""
    return [("state", name, "it is inside a function, so nothing describes it. Move it out, or say in HIDDEN_STATE in tests/debug/complete.py why nobody needs it") for name in sorted(hidden - set(HIDDEN_STATE))]


def hidden_in_source():
    """Only the plain ones, because a wrong answer would stop every push. The compiler knows them all, but only self-test asks it."""
    found = set()

    for path in glob.glob(REPOSITORY + "/src/**/*.c", recursive=True):
        name = os.path.relpath(path, REPOSITORY + "/src")
        code = re.sub(r"/\*.*?\*/", "", open(path).read(), flags=re.S) if not name.startswith(("platform/", "settings/building/")) else ""
        function = None

        for line in code.splitlines():
            start = re.sub(r"__attribute__\(\(.*?\)\)+ *", "", line)
            function = re.match(r"\w", start) and re.search(r"(\w+)\(", start) or function
            variable = re.match(r"\s+static ((?:\w+ )+(?:\* ?(?:const )?)*)(\w+)(?: = |[;,\[])", line)

            # A line of a macro belongs to whoever uses it.
            if variable and function and not line.endswith("\\") and not re.search(r"\* ?const $" if "*" in variable.group(1) else r"\bconst\b", variable.group(1)):
                found.add("%s %s.%s" % (name, function.group(1), variable.group(2)))

    return found


if __name__ == "__main__":
    found = missing(sys.argv[1]) + hidden_state(hidden_in_source())

    for what, name, why in found:
        print("%s %s: %s" % (what, name, why))

    sys.exit(bool(found))
