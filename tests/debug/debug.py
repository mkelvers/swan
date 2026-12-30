"""swan-debug: tests Swan without opening it. See docs/internals/debugging.md."""

import argparse, collections, concurrent.futures, fnmatch, json, os, re, select, shutil, signal, subprocess, sys, tempfile, time

sys.path.insert(0, os.path.dirname(os.path.realpath(__file__)))

from cases import CASES
from checker import Checker
from checks import CHECKS, NEEDS_THE_APP
from project import git, names_in, Project
from selftest import selftest
from session import build, CHECKED, clone, clone_known, Failed, FAST, forget_old, GIT, is_large, languages_in, languages_of, LARGE, Log, missing_servers, MOST_MB, part_from_swan, PLACE_MB, remove, REPOSITORY, RUNS, say, seconds_waited, Session, stop, turn, UNWATCHED, usual_memory


class BadScript(Exception):
    pass


def lines_of(source):
    for number, line in enumerate(source, 1):
        line = line.strip()

        if line and not line.startswith("#"):
            try:
                message = json.loads(line)
            except ValueError:
                message = None

            if not isinstance(message, dict):
                raise BadScript("line %d isn't a JSON object: %s" % (number, line[:200]))

            yield message


def typed(session):
    """A run that nobody goes on with would keep its place from the others."""
    source, rest, data = sys.stdin.fileno(), b"", True

    while data:
        if not select.select([source], [], [], max(0, session.until - time.time()))[0]:
            raise BadScript("no more input came within %d seconds" % session.limits[0])

        data = os.read(source, 1 << 16)
        *lines, rest = (rest + data).split(b"\n")

        for line in lines if data else [rest]:
            yield line.decode("utf-8", "replace")


def at_once(session, act, *arguments):
    return act(*arguments)


def follow(session, inputs, run=at_once):
    """Runs a script. An answer belongs to the input before it, so that one waits for the line after it."""
    inputs = iter(inputs)
    waiting = next(inputs, None)
    ok = True
    first = {"do": "start"}

    if waiting and waiting.get("do") == "start":
        first, waiting = waiting, next(inputs, None)

    started = [first]

    while started or waiting is not None:
        message = started.pop() if started else waiting
        answers = []

        if message is waiting:
            waiting = next(inputs, None)

        while waiting and waiting.get("do") == "answer":
            answers.append(waiting.get("text", ""))
            waiting = next(inputs, None)

        if message.get("do") == "start":
            if not isinstance(message.get("paths", []), list):
                raise BadScript("Swan can't be started like this: paths has to be a list")

            try:
                ok &= run(session, session.start, message.get("paths", ["."]), message.get("environment"), answers)["ok"]
            except (AttributeError, OSError, TypeError, ValueError) as error:
                raise BadScript("Swan can't be started like this: %s" % error)
        else:
            ok &= run(session, session.do, message, answers)["ok"]

    return ok


def options_of(arguments):
    return dict(source=arguments.source, languages=arguments.languages.split(","), seconds=arguments.seconds,
                memory=arguments.memory, hang=arguments.hang, keep=arguments.keep)


def replay(folder, show="none", line=None):
    """Runs the inputs of an earlier run again, on a new copy of its project. Returns the failure, or None."""
    options = json.load(open(folder + "/run.json"))

    if not os.path.isdir(options["project"]):
        sys.exit("its project is gone: " + options["project"])

    inputs = list(lines_of(open(folder + "/inputs.jsonl")))
    session = Session(show=show, line=line, **options)

    try:
        follow(session, inputs, line.run if line else at_once)
        return None, session
    except Failed as failed:
        return failed.failure, session
    finally:
        session.close()


def explain_in_turns(checker):
    return explain_replay(checker.living, checker.failure, turn)


def same_failure(one, other):
    # A main thread that is too slow is somewhere else each time.
    of = lambda failure: (failure["error"]["code"], failure.get("question"), failure["error"]["code"] != "hang" and failure.get("function"))

    return bool(other) and of(one) == of(other)


def explain_replay(session, failure, line=None):
    """Every failure comes with a command that shows it again, or an honest no."""
    again, second = replay(session.run, line=line)
    command = "just debug replay %s" % os.path.relpath(session.run, REPOSITORY)

    return session.log.add("run.replayed", reproduced=same_failure(failure, again), command=command,
                           failure=again and again["error"], log=second.run + "/events.jsonl")


def replay_again(arguments):
    folder = os.path.realpath(arguments.run)
    failure = None

    for line in open(folder + "/events.jsonl"):
        if '"run.failed"' in line:
            failure = json.loads(line)

    again, session = replay(folder, show="events")
    same = same_failure(failure, again) if failure else again is None
    session.log.add("run.replayed", None if same else {"code": "different", "message": "it ended in another way this time"}, show=True, reproduced=same,
                    failure=again and again["error"], log=session.run + "/events.jsonl")
    report_left_out(session.log)

    return 0 if same else 1


def report_left_out(log):
    if log.left_out:
        say({"kind": "run.left_out", "counts": dict(log.left_out), "failed": dict(log.failed), "log": log.file.name})


def languages_used(project, source):
    """The languages of its files, and those that can be inside them."""
    known = languages_of(source)
    names = names_in(git(project, "ls-files", "-z", "-co", "--exclude-standard"))

    if not names:
        names = [name for root, folders, files in os.walk(project) for name in files]

    names = {os.path.basename(name) for name in names}
    found = [language for language, details in known.items()
             if any(fnmatch.filter(names, pattern) for pattern in details["files"])]

    for language in found:
        rules = open("%s/queries/%s/highlights.scm" % (languages_in(source), language)).read()
        found += [inside for inside in re.findall(r"@code\.(\w+)", rules) + known[language]["needs"] if inside not in found and inside in known]

    return list(dict.fromkeys(found))


def checkers_for(folder, languages, arguments, log, only, small, case=None):
    source = os.path.realpath(arguments.source)
    options = options_of(arguments)
    options["languages"] = languages
    options["without_server"] = missing_servers(source, languages)
    project = Project(folder, options, files=arguments.files, seed=arguments.seed, case=case)
    changing = project.small(small)
    return [Checker(name, function, changing if changes else project, log, True, not changes) for name, function, changes in CHECKS if not only or name in only]


def run_checkers(checkers, arguments, log, unmade=(), **about):
    """Runs them, each failure once more, and sums it all up with the failures first."""
    started = time.time()
    source = os.path.realpath(arguments.source)
    jobs = min(arguments.jobs or 2, MOST_MB // max(arguments.memory, PLACE_MB))
    limits = {"at_once": jobs, "memory_mb": jobs * arguments.memory}
    say(log.add("check.started", checks=len(checkers), **limits, **about))

    build(source, CHECKED)

    if any(checker.timing for checker in checkers):
        build(source, FAST)

    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        list(pool.map(Checker.run, checkers))
        broken = [checker for checker in checkers if checker.failure]

        if not arguments.no_replay:
            for checker, answer in zip(broken, pool.map(explain_in_turns, broken)):
                say({**answer, "check": checker.name})

    results = [*unmade, *(result for checker in checkers for result in checker.results)]

    for what, reason in NEEDS_THE_APP.items():
        results.append(log.add("check.not_tested", case=None, check=what, target=None, reason=reason, needs_the_app=True))

    of = lambda status: [result for result in results if result["kind"] == "check." + status]
    silent = {name: tuple(more) for name, (_, _, _, *more) in CASES.items()}
    here = [result for result in of("not_tested") if not result.get("needs_the_app")]
    could_not = [result for result in here if not result["reason"].startswith(silent.get(result["case"], ()))]
    known = collections.Counter((result["case"], result["check"], result["reason"]) for result in here if result not in could_not)
    pick = lambda result, names: {name: result[name] for name in names if result.get(name) is not None}
    summary = {"kind": "check.summary", "ok": not of("failed"), "failed": len(of("failed")), "passed": len(of("passed")), "not_tested": len(of("not_tested")),
               "failures": [pick(result, ("case", "check", "target", "expected", "found", "where", "reason", "log", "at_seq")) for result in of("failed")],
               "not_tested_here": [pick(result, ("case", "check", "target", "reason", "trace")) for result in could_not],
               "known_not_tested": [{"case": case, "check": check, "reason": reason, "results": count} for (case, check, reason), count in known.items()],
               "needs_the_real_app": {result["check"]: result["reason"] for result in of("not_tested") if result.get("needs_the_app")},
               "passed_checks": dict(collections.Counter(result["check"] for result in of("passed"))), **about, **limits,
               "seconds": round(time.time() - started, 1), "seconds_waited": seconds_waited(), "log": log.file.name}
    log.add("check.summary", **{name: value for name, value in summary.items() if name not in ("kind", "ok")})
    say(summary)

    return 1 if of("failed") else 4 if could_not else 0


def new_log():
    os.makedirs(RUNS, exist_ok=True)
    folder = tempfile.mkdtemp(prefix="check-", dir=RUNS)
    part_from_swan(folder)

    return folder, Log(folder + "/events.jsonl", "none")


def check(arguments):
    project = os.path.realpath(arguments.folder)
    ask = lambda *question: subprocess.run([GIT, "-C", project, *question], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, errors="replace").stdout.strip()

    if not os.path.exists(project + "/.git") and ask("ls-files", "--error-unmatch", "."):
        sys.exit("this is a part of a repository, so give the whole one: %s" % ask("rev-parse", "--show-toplevel"))

    folder, log = new_log()
    languages = languages_used(project, os.path.realpath(arguments.source)) if arguments.languages == "auto" else arguments.languages.split(",")
    os.mkdir(folder + "/small")
    checked, untested = project, []

    try:
        if os.path.exists(project + "/.git") and is_large(project):
            names = names_in(git(project, "ls-files", "-z", "-co", "--exclude-standard"))
            whole = lambda name: os.path.isdir(project + "/" + name) and not os.path.islink(project + "/" + name)  # A repository inside this one.

            # What builds leave behind can be most of the files, and Swan reads all code in it for a language server.
            if 0 < len(names) <= LARGE and not any(map(whole, names)):
                checked = folder + "/known"
                os.mkdir(checked)
                clone_known(project, checked, names)
                untested.append(log.add("check.not_tested", case=None, check="ignored files", target=None, reason="with what Git ignores, the project has more than %d files" % LARGE))

        arguments.memory = arguments.memory or usual_memory(project)
        checkers = checkers_for(checked, languages, arguments, log, arguments.only and arguments.only.split(","), folder + "/small")

        return run_checkers(checkers, arguments, log, untested, project=project, languages=languages)
    finally:
        for made in ("small", "known"):
            remove(folder + "/" + made)


def cases(arguments):
    parts = arguments.only.split(",") if arguments.only else [""]
    chosen = [name for name in CASES if any(part in name for part in parts)]

    if not all(any(part in name for name in CASES) for part in parts):
        sys.exit("these are the cases: " + ", ".join(CASES))
    elif arguments.languages != "auto":
        sys.exit("each case has its own languages")

    folder, log = new_log()
    arguments.memory = arguments.memory or PLACE_MB
    checkers, unmade = [], []

    try:
        for i, name in enumerate(chosen):
            make, languages, only, *_ = CASES[name]
            project = "%s/case%d" % (folder, i)
            os.mkdir(project)

            try:
                make(project)
                checkers += checkers_for(project, languages.split(","), arguments, log, only.split(","), None, name)
            except (OSError, subprocess.CalledProcessError) as error:
                unmade.append(log.add("check.not_tested", case=name, check=only, target=None, reason="its project can't be made: %s" % error))

        return run_checkers(checkers, arguments, log, unmade, checkout=os.path.realpath(arguments.source), cases=chosen)
    finally:
        for name in os.listdir(folder):
            if name.startswith("case"):
                shutil.rmtree(folder + "/" + name)


def run(arguments):
    try:
        script = open(arguments.script).readlines() if arguments.script != "-" else None
    except (OSError, UnicodeDecodeError) as error:
        sys.exit("the script can't be read: %s" % error)

    session = Session(arguments.folder, show="all" if arguments.all else "events", timing=arguments.timing, **options_of(arguments))
    failure = None
    code = 1

    try:
        ok = follow(session, lines_of(typed(session) if script is None else script))
        session.log.add("run.result", None if ok else {"code": "input_failed", "message": "an input could not be done"})
        code = 0 if ok else 1
    except BadScript as error:
        session.log.add("run.result", {"code": "failed", "message": str(error)})
    except Failed as failed:
        failure = failed.failure
        session.log.add("run.result", failure["error"])
        code = 3 if failure["error"]["code"] == "unanswered" else 2
    finally:
        session.close()

    if failure and not arguments.no_replay:
        explain_replay(session, failure)  # Only now, because two runs can't have the copy of a large project.

    report_left_out(session.log)

    return code


def test_itself(arguments):
    folder, log = new_log()
    os.mkdir(folder + "/project")

    try:
        failures, counts = selftest(folder + "/project", log)
    finally:
        shutil.rmtree(folder + "/project")

    summary = {"kind": "check.summary", "ok": not failures, "failed": len(failures), **counts}
    log.add("check.summary", **{name: value for name, value in summary.items() if name not in ("kind", "ok")})
    say(summary)

    return 1 if failures else 0


def install(arguments):
    """Lets Swan install its servers, and keeps them for later runs."""
    kept = REPOSITORY + "/build/debug/servers"

    with tempfile.TemporaryDirectory() as empty:
        session = Session(empty, show="events", without_server=[], internet=True, **options_of(arguments))

    try:
        session.start(["."])
        done = session.do({"do": "action", "name": "language: install servers", "seconds": arguments.seconds})
        made = session.home + "/Library/Application Support/Swan/Servers"
        os.makedirs(kept, exist_ok=True)

        for name in os.listdir(made) if os.path.isdir(made) else ():
            if os.path.isfile(made + "/" + name):
                shutil.copy(made + "/" + name, kept)
            elif not os.path.exists(kept + "/" + name):
                clone(made + "/" + name, kept + "/" + name)

        missing = missing_servers(session.options["source"], session.options["languages"])
        session.log.add("run.result", {"code": "missing", "message": "no server for " + ", ".join(missing)} if missing else None, settled=done["settled"], notices=session.state["notices"],
                        show=True, servers=sorted(name for name in os.listdir(kept) if os.path.isdir(kept + "/" + name)))

        return 1 if missing else 0
    except Failed:
        return 2
    finally:
        session.close()
        report_left_out(session.log)


def main():
    parser = argparse.ArgumentParser(prog="just debug", description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)

    def add(name, help, function):
        command = commands.add_parser(name, help=help)
        command.set_defaults(function=function)
        command.add_argument("--source", default=REPOSITORY, help="another checkout of Swan, whose src/ is built")
        command.add_argument("--languages", default="c", help="installed ones, separated by commas")
        command.add_argument("--seconds", type=int, default=600)
        command.add_argument("--memory", type=int, help="in MB for each Swan with its servers, usually %d, and %d for a large project" % (PLACE_MB, MOST_MB))
        command.add_argument("--hang", type=float, default=15, help="seconds without a turn of the main thread")
        command.add_argument("--keep", action="store_true", help="don't remove the copy of the project afterwards")
        command.add_argument("--no-replay", action="store_true", help="don't run a failure a second time")

        return command

    one = add("run", "does what a script says and writes what happens", run)
    one.add_argument("folder")
    one.add_argument("script", nargs="?", default="-")
    one.add_argument("--timing", action="store_true", help="an optimized program that only records how long each input takes")
    one.add_argument("--all", action="store_true", help="also show what only the log has otherwise")

    all = add("check", "runs every check on a project and sums them up", check)
    all.add_argument("folder")
    all.add_argument("--only", help="names of checks, separated by commas")
    known = add("cases", "runs the checks on projects in which Swan was wrong once", cases)
    known.add_argument("--only", help="words from the names of cases, separated by commas")

    for command in (all, known):
        command.add_argument("--files", type=int, default=10, help="how many files to look at")
        command.add_argument("--jobs", type=int, choices=(1, 2), help="how many checks run at once, each with a Swan of its own, but only 1 if it may use more than %d MB" % PLACE_MB)
        command.add_argument("--seed", type=int, default=1)
        command.set_defaults(languages="auto")

    again = commands.add_parser("replay", help="does what an earlier run did, on a new copy of its project")
    again.add_argument("run", help="the folder of the run, as in run.replayed")
    again.set_defaults(function=replay_again)

    itself = commands.add_parser("self-test", help="whether every part of Swan can be reached and seen")
    itself.set_defaults(function=test_itself)

    add("install", "lets Swan download servers and keeps them for all runs, which needs the internet", install)

    for number in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
        signal.signal(number, stop)

    arguments = parser.parse_args()

    for name, path in vars(arguments).items():
        if name in ("folder", "script", "run", "source") and path != "-" and not os.path.exists(path):
            parser.error("%s doesn't exist" % path)
        elif name in ("folder", "run", "source") and not os.path.isdir(path):
            parser.error("%s isn't a folder" % path)
        elif name == "source" and not os.path.isfile(languages_in(path) + "/languages.toml"):
            parser.error("%s isn't a checkout of Swan" % path)
        elif name == "run" and not os.path.exists(path + "/run.json"):
            parser.error("%s isn't the folder of a run" % path)
        elif name == "run":
            os.utime(path)  # Old ones are removed below.

    unknown = set(arguments.languages.split(",")) - set(languages_of(arguments.source)) - {"auto"} if "languages" in arguments else ()

    if getattr(arguments, "memory", None) and not 0 < arguments.memory <= MOST_MB:
        parser.error("a run can have %d MB at most" % MOST_MB)

    if arguments.command == "check" and arguments.only and set(arguments.only.split(",")) - {name for name, _, _ in CHECKS}:
        parser.error("the checks are " + ", ".join(name for name, _, _ in CHECKS))

    if unknown:
        parser.error("there is no language called %s" % ", ".join(sorted(unknown)))

    # A hook of Git has these, and then every question about a copy would go to the repository of the hook.
    for name in [name for name in os.environ if name.startswith("GIT_")]:
        del os.environ[name]

    # The user's own settings could sign the commits of a project that is made here.
    os.environ.update(GIT_CONFIG_GLOBAL="/dev/null", GIT_CONFIG_NOSYSTEM="1", **UNWATCHED)

    sys.stdout.reconfigure(errors="backslashreplace")

    for folder in ("programs", "runs", "projects", "compiling"):
        forget_old(REPOSITORY + "/build/debug/" + folder)

    # Below everything that isn't a check, as docs/internals/checks.md explains.
    os.nice(max(0, 10 - os.nice(0)))

    sys.exit(arguments.function(arguments))


if __name__ == "__main__":
    main()
