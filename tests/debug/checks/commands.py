"""Whether everything that can be done ends without a crash."""

import os


def check_commands(checker):
    """Whether each command and action ends without a crash. What they do is up to the other checks."""
    names = [line.split('"')[1].lower() for line in open(checker.session.program + "/commands.h")]
    folder = os.path.join(checker.options["source"], "src/actions")
    actions = sorted("%s: %s" % (part, name[:-2].replace("_", " ")) for part in os.listdir(folder) if os.path.isdir(folder + "/" + part) for name in os.listdir(folder + "/" + part) if name.endswith(".c"))
    checker.do({"do": "write", "path": "swan-debug-commands.txt", "text": "one two\nthree\n"})
    done = []

    for kind, names in (("command", names), ("action", actions)):
        for name in names:
            if name in ("none", "language: install servers"):
                continue

            checker.do({"do": "open", "path": "swan-debug-commands.txt", "settle": False})
            checker.do({"do": kind, "name": name, "seconds": 5}, {"open": [""], "save_as": [""]}.get(name, []), may_fail=True)

            if kind == "action":
                checker.do({"do": "key", "key": "escape"})

            done.append(name)

    checker.about = ("commands", "each of them once")
    checker.compare(len(done), len(done), names=done)
    checker.do({"do": "kill", "paths": ["."]}, ["Delete"])
    checker.do({"do": "shell", "run": "rm -f swan-debug-commands.txt"})
