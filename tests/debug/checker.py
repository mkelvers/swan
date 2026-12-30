"""One check: a Swan of its own, and what was found with it. A check never passes because it had nothing to look at."""

import base64, json, os, random, traceback

from project import first_difference, git, size_of
from session import Failed, Session, turn


class Checker:
    """One check, with a Swan of its own."""

    def __init__(self, name, function, project, log, show, in_place):
        self.timing = name == "speed"
        self.in_place = in_place
        self.name = name
        self.function = function
        self.shared = project
        self.options = project.options
        self.log = log
        self.show = show
        self.random = random.Random("%s %s" % (project.seed, name))
        self.results = []
        self.living = None
        self.failure = None
        self.about = (name, None)
        self.files = project.files
        self.language = project.language
        self.watched = {}

    # What was found

    def result(self, status, expected=None, found=None, where=None, reason=None, **more):
        check, target = self.about
        error = {"code": "wrong", "message": reason or "Swan differs from the independent answer"} if status == "failed" else None
        event = self.log.add("check." + status, error, show=status == "failed" and self.show, case=self.shared.case, check=check, target=target, expected=expected, found=found,
                             where=where, reason=reason, log=self.living and self.living.run + "/events.jsonl", at_seq=self.living and self.living.log.seq, **more)
        self.results.append(event)

        return status == "passed"

    def differs(self, reason=None, **more):
        """Swan isn't wrong if what it was compared with has changed meanwhile. That doesn't excuse a stop or an input that can't be done."""
        changed = [name for name, stamp in self.watched.items() if stamp != self.stamp(name)] if self.in_place else []

        if changed:
            return self.result("not_tested", reason="something else changed %s while this ran" % (changed[0] or "the project"), **more)

        return self.result("failed", reason=reason, **more)

    def compare(self, expected, found, where=None, **more):
        """One result. Both sides are cut to where they start to differ."""
        if expected == found:
            return self.result("passed", expected=size_of(expected), found=size_of(found), where=where, **more)

        if isinstance(expected, bytes):
            at = first_difference(expected, found)
            more.update(expected_bytes=len(expected), found_bytes=len(found))
            where = {**(where or {}), "offset": at, "line": expected[:at].count(b"\n") + 1}
            expected, found = (repr(side[max(0, at - 20):at + 40]) for side in (expected, found))
        elif isinstance(expected, dict):
            keys = [key for key in list(expected) + [key for key in found if key not in expected] if expected.get(key) != found.get(key)]
            more["differences"] = len(keys)
            expected, found = ({key: side.get(key) for key in keys[:10]} for side in (expected, found))
        elif isinstance(expected, list) and isinstance(found, list):
            at = first_difference(expected, found)
            more.update(expected_count=len(expected), found_count=len(found), first_difference=at)
            expected, found = expected[at:at + 5], found[at:at + 5]

        return self.differs(expected=expected, found=found, where=where, **more)

    # The program under test

    @property
    def session(self):
        if not self.living:
            self.living = Session(self.shared.folder, timing=self.timing, in_place=self.in_place, line=turn, **self.options)
            turn.run(self.living, self.living.start, ["."], {"SWAN_DEBUG_TEXT": "1"})

        return self.living

    def do(self, message, answers=(), may_fail=False):
        session = self.session

        done = turn.run(session, session.do, {"seconds": 60, **message}, answers)

        if not done["ok"] and not may_fail:
            self.result("failed", reason="%s can't be done: %s" % (json.dumps(message)[:300], done["error"]["message"]))

        if done.get("settled") is False:
            swan = done["waiting_for"] in ("background work", "a timer", "drawing")
            self.about = (self.name, self.about[1])
            self.result("failed" if swan else "not_tested", where={"input": message.get("do"), "name": message.get("name")},
                        reason="%s still goes on after %.0f seconds" % (done["waiting_for"], done["ms"] / 1000))

        return done

    def get(self, what, **more):
        done = self.do({"do": "get", "what": what, **more})
        answer = next((event for event in self.session.events if event["kind"] == "answer." + what), None)

        return answer if done["ok"] else None

    def bytes_of(self, what):
        path = self.session.run + "/answer"
        self.get(what, to=path)

        return open(path, "rb").read()

    @property
    def state(self):
        return self.session.state

    @property
    def project(self):
        return self.session.project

    def path(self, name):
        return os.path.join(self.project, name)

    def stamp(self, name):
        try:
            found = os.lstat(os.path.join(self.shared.folder, name))
            return found.st_mtime_ns, found.st_size, found.st_ino
        except OSError:
            return None

    def watch(self, names):
        """What the next results are about. A project that is used where it is can change meanwhile, which isn't a mistake of Swan."""
        self.watched = {name: self.stamp(name) for name in names}

    def open(self, name):
        self.watch([name])
        self.do({"do": "open", "path": name})

        return self.has_opened(name)

    def has_opened(self, name):
        """The files of a project are all of a kind that Swan opens."""
        tabs = (self.state or self.get("state"))["tabs"]  # A timing run only has a state if asked.
        opened = any(tab["current"] and tab["path"] == self.path(name) for tab in tabs)

        if not opened:
            self.about = ("opening", name)
            self.differs(expected=name, found=next((tab["path"] for tab in tabs if tab["current"]), None), reason="Swan didn't open the file")

        return opened

    def disk(self, name):
        with open(self.path(name), "rb") as file:
            return file.read()

    def git(self, *arguments, data=None):
        return self.git_in("", *arguments, data=data)

    def git_in(self, folder, *arguments, data=None):
        """With the settings of the run, as Swan has them too."""
        return git(self.path(folder), *arguments, data=data, environment=self.session.surroundings, copy=not self.in_place)

    def run(self):
        try:
            self.function(self)
        except Failed as failed:
            self.failure = failed.failure
            error = failed.failure["error"]
            self.result("failed", reason="Swan stopped: %s" % error["message"], stopped=error["code"], last_input=failed.failure["last_input"],
                        where={"at": failed.failure.get("at"), "function": failed.failure.get("function")})

        except Exception:
            self.result("not_tested", reason="the check itself is broken", trace=traceback.format_exc().splitlines()[-8:])
        finally:
            if self.living:
                if any(result["kind"] == "check.failed" for result in self.results):
                    self.living.keep_project()

                self.living.close()

        if not self.results:
            self.result("not_tested", reason="nothing in this project shows it")

        return self

    def write(self, name, data):
        self.do({"do": "write", "path": name, "base64": base64.b64encode(data).decode()})

    def write_back(self, name, data):
        """Leaves the file as it was for the next one."""
        self.write(name, data)

        if any(tab["modified"] and tab["current"] for tab in self.state["tabs"]):
            self.do({"do": "close_tab"}, ["Don\u2019t Save"])


def place_now(checker):
    selection = checker.state["editor"]["selections"][0]

    return [selection["start"]["offset"], selection["end"]["offset"]]


def place_line(checker):
    return checker.state["editor"]["selections"][0]["start"]["line"]
