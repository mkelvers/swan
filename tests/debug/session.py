"""Runs swan-debug in a process of its own, keeps everything that it says, and explains how it ended."""

import base64, collections, contextlib, ctypes, fcntl, glob, hashlib, json, os, queue, re, select, shutil, signal, stat, subprocess, sys, tempfile, threading, time

HERE = os.path.dirname(os.path.realpath(__file__))
REPOSITORY = os.path.dirname(os.path.dirname(HERE))
# What AppKit says when it looks for the other programs and finds the walls.
WALLED = re.compile(r"_LSModifyNotification|com\.apple\.hiservices-xpcservice|message reply handler: Connection invalid")
# What Swan reads while it runs, with where a checkout has it. The icons are downloaded, so they come from this one.
RESOURCES = {"icons": "build/icons", "keys": "resources/keys", "recipes": "resources/languages", "shaders": "src/platform/mac/shaders", "themes": "resources/themes"}
RUNS = os.path.join(REPOSITORY, "build/debug/runs")
CHECKED = "-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all"
FAST = "-g -O2"
LARGE = 3000  # Files.
SHELL_SECONDS = 120
TURN_SECONDS = 50  # How long others wait at most.
PLACES = 2  # For the checks of all worktrees together, and as many for single runs, which then never wait for a check.
PLACE_MB = 1536
MOST_MB = PLACES * PLACE_MB
KEPT_SECONDS = 3 * 24 * 3600
libc = ctypes.CDLL(None, use_errno=True)

# What happens so often that only the log has it, unless it fails.
QUIET = {"file.stamp", "file.is_folder", "file.is_link", "file.resolve", "file.compose", "file.list", "file.read", "place.config",
         "place.data", "place.resource", "place.temporary", "program.look", "program.filter", "job.started", "job.done",
         "timer.set", "timer.fired", "window.font", "window.drawn", "app.call", "state.private", "main.busy",
         "clipboard.has_files", "recovery.orphan", "input.received", "state.first", "server.printed"}
MOST_CHANGES = 40  # In one event of the output.
SAME = 5  # How many events of one kind a single input shows.
# Whose failure is an answer like any other.
QUESTIONS = {"file.stamp", "file.resolve", "program.look", "recovery.orphan"}


# Found before a run that could change it.
GIT = shutil.which("git")
# Its file monitor would write into the project of the user, and stay after the run.
UNWATCHED = {"GIT_CONFIG_COUNT": "1", "GIT_CONFIG_KEY_0": "core.fsmonitor", "GIT_CONFIG_VALUE_0": "false"}


class Failed(Exception):
    """The run is over. The log says why."""

    def __init__(self, failure):
        super().__init__(failure["error"]["message"])
        self.failure = failure


def clone(source, target):
    if libc.clonefile(os.fsencode(source), os.fsencode(target), 0) != 0:
        done = subprocess.run(["cp", "-cR", source, target], stderr=subprocess.PIPE)
        closed = closed_in(source)

        for path in closed:
            copy = target + path[len(source):]
            parent = os.path.dirname(copy)
            mode = os.stat(parent).st_mode
            os.chmod(parent, mode | 0o700)

            if os.path.isdir(path) and not os.path.islink(path):
                os.makedirs(copy, exist_ok=True)
            elif not os.path.lexists(copy):
                os.close(os.open(copy, os.O_CREAT | os.O_WRONLY))

            os.chmod(copy, os.lstat(path).st_mode & 0o777, follow_symlinks=False)
            os.chmod(parent, mode)

        if done.returncode != 0 and not closed:
            raise OSError(done.stderr.decode("utf-8", "replace"))


def may_read_link(path):
    try:
        return bool(os.readlink(path))
    except PermissionError:
        return False


def closed_in(source):
    """What nobody may read, so that the copy can only have its name. A link counts by itself, not by where it leads."""
    closed = []
    shut = lambda path, how: not may_read_link(path) if os.path.islink(path) else not os.access(path, how)

    if shut(source, os.R_OK | os.X_OK if os.path.isdir(source) else os.R_OK):
        return [source]

    for root, folders, files in os.walk(source):
        found = [name for name in folders if shut(os.path.join(root, name), os.R_OK | os.X_OK)]
        folders[:] = [name for name in folders if name not in found]
        closed += [os.path.join(root, name) for name in found + [name for name in files if shut(os.path.join(root, name), os.R_OK)]]

    return closed


def copy_git(source, target):
    """For a project whose files of Git are in another folder, such as a worktree, which shares them."""
    ask = lambda what: os.path.realpath(subprocess.check_output([GIT, "-C", source, "rev-parse", "--path-format=absolute", what], text=True).strip())
    common, own = ask("--git-common-dir"), ask("--absolute-git-dir")
    link = target + "/.git"
    clone(common, link)
    remove(link + "/worktrees")

    if own != common:
        # What the main checkout is in the middle of, such as a merge, isn't shared.
        inside = ["info/sparse-checkout", "logs/HEAD", "refs/bisect"]

        for name in os.listdir(link) + inside:
            if name[0].isupper() or name.endswith(".lock") or name in ("index", "config.worktree", "rebase-merge", "rebase-apply", "sequencer", *inside):
                remove(link + "/" + name)

        for name in os.listdir(own) + inside:
            if name not in ("commondir", "gitdir", "logs", "refs", "info") and not name.endswith(".lock") and os.path.lexists(own + "/" + name):
                os.makedirs(os.path.dirname(link + "/" + name), exist_ok=True)
                replace(own + "/" + name, link + "/" + name)

    # Writing through a link would change the file of the user.
    replace(os.path.realpath(common + "/config"), link + "/config")

    for change in (["core.bare", "false"], ["--unset-all", "core.worktree"]):
        subprocess.run([GIT, "config", "--file", link + "/config", *change])


def replace(source, target):
    remove(target)
    clone(source, target)


def git_is_lost(source, target):
    """A folder inside a repository has no Git of its own, the submodules of a worktree look for theirs at the old place, and links lead out."""
    link = source + "/.git"

    if identity(link):
        elsewhere = subprocess.run([GIT, "config", "--file", link + "/config", "core.worktree"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout

        if elsewhere or any(os.path.islink(link + "/" + name) for name in ("HEAD", "config", "index", "logs", "objects", "packed-refs", "refs", "refs/heads")):
            return True
        elif not os.path.exists(source + "/.gitmodules"):
            return False

    says = lambda folder: subprocess.run([GIT, "--no-optional-locks", "-C", folder, "status", "--porcelain", "--branch"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout

    return says(source) != says(target)


def made_here(folder):
    """The path in this project to what swan-debug makes. The copies in it would be copied as well, more of them each time."""
    made = os.path.realpath(REPOSITORY + "/build/debug")

    return os.path.relpath(made, folder) if made.startswith(folder + "/") else None


def clone_without(source, target, left_out):
    """The paths in it that are left out can be thousands, each in a folder that has more."""
    inside = collections.defaultdict(list)

    for path in left_out:
        first, _, rest = path.partition("/")
        inside[first].append(rest)

    os.mkdir(target)

    for name in os.listdir(source):
        if "" in inside.get(name, ()):
            continue
        elif os.path.islink(source + "/" + name):
            os.symlink(os.readlink(source + "/" + name), target + "/" + name)
        elif name in inside:
            clone_without(source + "/" + name, target + "/" + name, inside[name])
        else:
            clone(source + "/" + name, target + "/" + name)


def clone_project(source, target, left_out=()):
    left_out = [path for path in (made_here(source), *left_out) if path]

    if left_out:
        clone_without(source, target, left_out)
    else:
        clone(source, target)

    if os.path.exists(source + "/.git") and not identity(target + "/.git"):
        remove(target + "/.git")
        copy_git(source, target)


def part_from_swan(folder):
    """What is copied into the folder isn't in the repository of Swan. Git gives up at a file like this, and Swan drops every variable that could tell Git."""
    with open(folder + "/.git", "w") as file:
        file.write("not a repository\n")


def is_large(folder, left_out=()):
    """Whether copying it for every run would keep the whole computer busy with its files."""
    count = 0
    left_out = {os.path.join(folder, path) for path in (made_here(folder) or ".git", *left_out)}

    for root, folders, files in os.walk(folder):
        folders[:] = [name for name in folders if name != ".git" and os.path.join(root, name) not in left_out]
        count += sum(os.path.join(root, name) not in left_out for name in files)

        if count > LARGE:
            return True

    return False


def kept_copy(source):
    """A copy that is used again and again: only what differs from the project is written. Returns it with its lock."""
    folder = REPOSITORY + "/build/debug/projects/" + hashlib.sha1(source.encode()).hexdigest()[:12]
    os.makedirs(folder, exist_ok=True)
    lock = open(folder + "/lock", "w")

    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        print("waiting for another run with this project to end", file=sys.stderr, flush=True)
        fcntl.flock(lock, fcntl.LOCK_EX)

    target = folder + "/project"
    part_from_swan(folder)
    os.utime(folder)

    if not identity(target) or not update(source, target):
        remove(target)
        remove(folder + "/unfinished")
        clone_project(source, folder + "/unfinished")
        os.rename(folder + "/unfinished", target)

    return target, lock


def update(source, target):
    """Makes the copy like the project again. Returns False if that didn't work."""
    left_out = made_here(source)
    sync = lambda one, other, *more: subprocess.run(["/usr/bin/rsync", "-a", "--delete", *more, one + "/", other + "/"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0
    link = source + "/.git"

    if not sync(source, target, "--exclude=/.git", *(["--exclude=/" + left_out] if left_out else [])):
        return False
    elif identity(link) and identity(target + "/.git"):
        return sync(link, target + "/.git")

    remove(target + "/.git")

    if identity(link):
        clone(link, target + "/.git")
    elif os.path.exists(link):
        copy_git(source, target)

    return True


def forget_old(folder):
    """What nobody has used for days."""
    for name in os.listdir(folder) if os.path.isdir(folder) else ():
        path = os.path.join(folder, name)

        if time.time() - os.path.getmtime(path) > KEPT_SECONDS:
            remove(path)


def languages_in(source):
    """Older checkouts have them somewhere else."""
    folder = source + "/" + RESOURCES["recipes"]

    return folder if os.path.isdir(folder) else source + "/languages"


def version_of(source, flags):
    compiler = subprocess.run(["clang", "--version"], stdout=subprocess.PIPE, text=True).stdout
    parts = [flags, compiler, str(RESOURCES)]

    for folder, wanted in ((source + "/src", None), (source + "/languages", None), (source + "/resources", None), (HERE, (".c", ".h", ".m", ".sh")), (REPOSITORY, ("justfile",)), (REPOSITORY + "/tests", ("compile.sh",))):
        for root, folders, files in os.walk(folder):
            folders[:] = [] if folder.startswith(REPOSITORY) and wanted and len(wanted) == 1 else sorted(folders)

            for name in sorted(files):
                if not wanted or name.endswith(wanted):
                    path = os.path.join(root, name)
                    parts.append(os.path.relpath(path, folder) + hashlib.sha1(open(path, "rb").read()).hexdigest())

    return hashlib.sha1("\n".join(parts).encode()).hexdigest()[:12]


def build(source, flags):
    """The folder with the program for this source and all that it needs. Each version of it is made once."""
    programs = REPOSITORY + "/build/debug/programs"
    os.makedirs(programs, exist_ok=True)

    while True:
        version = version_of(source, flags)
        target = os.path.join(programs, version)

        if os.path.exists(target):
            os.utime(target)
            return target

        with open(REPOSITORY + "/build/debug/lock", "w") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)  # Two agents in one checkout would remove each other's libraries.

            if os.path.exists(target):
                continue

            made = tempfile.mkdtemp(prefix=target + ".")
            done = subprocess.run(["just", "--justfile", REPOSITORY + "/justfile", "compile-debug", source, made, flags],
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")

            if version_of(source, flags) != version:  # Someone changed it meanwhile, so what this is made of isn't known.
                shutil.rmtree(made)
                continue

            if done.returncode != 0:
                shutil.rmtree(made, ignore_errors=True)
                raise SystemExit("\n".join(list(dict.fromkeys(done.stdout.splitlines()))[:60]) + "\nswan-debug doesn't compile")


            for name, place in RESOURCES.items():
                place = languages_in(source) if name == "recipes" else os.path.join(REPOSITORY if place.startswith("build/") else source, place)

                if os.path.exists(place):  # Older checkouts don't have all of them.
                    clone(place, made + "/" + name)

            clone(os.path.join(REPOSITORY, "build/home/Library/Application Support/Swan/Languages"), made + "/grammars")
            schemas = (source + "/build/generated/settings.schema.json", source + "/src/settings.schema.json")
            shutil.copy(next(filter(os.path.exists, schemas)), made)
            os.rename(made, target)


def children_of(pid):
    room = (ctypes.c_int * 1024)()
    count = libc.proc_listchildpids(pid, room, ctypes.sizeof(room))
    found = list(room[:max(0, count)])

    for child in list(found):
        found += children_of(child)

    return found


def name_of(pid):
    room = ctypes.create_string_buffer(4096)

    libc.proc_pidpath(pid, room, len(room))

    return "%s %d" % (os.path.basename(room.value.decode("utf-8", "replace")), pid)


def born(pid):
    """Another process can have the same number later, but not the same start."""
    room = (ctypes.c_uint64 * 40)()

    return room[10] if libc.proc_pid_rusage(pid, 4, room) == 0 else None


def usage_of(pid):
    """Memory in use, and instructions and processor time so far."""
    room = (ctypes.c_uint64 * 40)()

    if libc.proc_pid_rusage(pid, 4, room) != 0:
        return 0, 0, 0

    return room[9], room[31], room[2] + room[3]


def stack_of(pid):
    """Every thread with what it is doing, from the outside: this works after a crash and during a hang."""
    try:
        with tempfile.NamedTemporaryFile() as file:  # Without one, it leaves its own in /tmp.
            subprocess.run(["/usr/bin/sample", str(pid), "1", "20", "-mayDie", "-file", file.name], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60)
            text = open(file.name, errors="replace").read()
    except subprocess.TimeoutExpired:
        return []

    threads, deepest = [], 0

    for line in text.partition("Call graph:")[2].partition("Total number in stack")[0].splitlines():
        found = re.match(r"^([ +!:|]*)(\d+) (.+)$", line)

        if not found:
            continue

        depth, what = len(found.group(1)), found.group(3)

        if what.startswith("Thread_"):
            threads.append({"thread": "main" if "main-thread" in what else what.split()[0], "frames": []})
            deepest = 0
        elif threads and depth > deepest:  # Only the first branch, which is where it was most of the time.
            deepest = depth
            place = re.match(r"(.+?)\s+\(in ([^)]*)\).*?(\S+\.[cmh]:\d+)?$", what)
            name = place.group(1) if place else what
            threads[-1]["frames"].append({"function": name, "in": place and place.group(2), "at": place and place.group(3)})

    for thread in threads:
        names = [frame["function"] for frame in thread["frames"]]

        if "_sigtramp" in names:
            thread["crashed"] = True
            thread["frames"] = thread["frames"][:names.index("_sigtramp")]

        thread["frames"].reverse()

    return [thread for thread in threads if not any(frame["function"] == "guard_main" for frame in thread["frames"])]


def flatten(value, path=()):
    if isinstance(value, dict) and value:
        for name, inner in value.items():
            yield from flatten(inner, path + (name,))
    elif isinstance(value, list) and value:
        names = [inner.get("path") if isinstance(inner, dict) else None for inner in value]
        known = all(names) and len(set(names)) == len(names)

        for i, inner in enumerate(value):
            if known:
                yield path + (names[i],), json.dumps(inner)
            else:
                yield from flatten(inner, path + (i,))
    else:
        yield path, json.dumps(value)


def changes_between(old, new):
    before, after = dict(flatten(old)), dict(flatten(new))
    places = [place for place in list(before) + [new for new in after if new not in before] if before.get(place) != after.get(place)]
    inside = {place[:i] for place in places for i in range(len(place))}
    places = [place for place in places if place not in inside]  # Something that is no longer empty.

    return [{"path": list(place), "from": json.loads(before.get(place, "null")), "to": json.loads(after.get(place, "null"))} for place in places]


def languages_of(source):
    """From languages.toml, with only what is needed here, as this Python can't read TOML."""
    found = collections.OrderedDict()
    current = None

    for line in open(languages_in(source) + "/languages.toml"):
        section = re.match(r"\[(language\.)?([\w-]+)\]", line)

        if section:
            current = {"files": [], "server": None, "needs": []} if section.group(1) else None

            if current is not None:
                found[section.group(2)] = current
        elif current is not None:
            name, _, value = line.partition("=")

            if name.strip() in ("files", "needs"):
                current[name.strip()] = re.findall(r'"([^"]*)"', value)
            elif name.strip() == "server":
                current["server"] = value.strip().strip('"')

    return found


def missing_servers(source, languages):
    """Those of these languages whose server isn't here. Swan would download it in every run."""
    known = languages_of(source)
    has = lambda name: name is None or (name == "clangd" and shutil.which("clangd")) or glob.glob("%s/build/debug/servers/%s-*" % (REPOSITORY, name))

    return [name for name in languages if name in known and not has(known[name]["server"])]


def identity(folder):
    """Which folder it is. None if there is none, or a link to one, which a script can have put in its place."""
    try:
        about = os.lstat(folder)
    except FileNotFoundError:
        return None

    return (about.st_dev, about.st_ino) if stat.S_ISDIR(about.st_mode) else None


def remove(folder):
    """Never what a link leads to."""
    if os.path.lexists(folder) and not identity(folder):
        os.unlink(folder)
        return

    shutil.rmtree(folder, ignore_errors=True)

    if os.path.lexists(folder):
        try:
            open_folders(folder)
        except OSError:
            pass  # What belongs to someone else stays.

        shutil.rmtree(folder, ignore_errors=True)


def open_folders(folder):
    """Go makes the folders of its modules read-only, and a script can close or lock one."""
    os.chflags(folder, 0, follow_symlinks=False)
    os.chmod(folder, 0o700)

    for entry in os.scandir(folder):
        if entry.is_dir(follow_symlinks=False):
            open_folders(entry.path)
        elif entry.stat(follow_symlinks=False).st_flags:
            os.chflags(entry.path, 0, follow_symlinks=False)


stopping = threading.Event()
waited = {"line": [], "memory": []}  # From when until when.


def seconds_waited():
    """For how long this command stood still, by what it waited for. Two of its checks can wait at the same time."""
    total, until = {}, 0

    for start, end, what in sorted((*times, what) for what, all in waited.items() for times in all):
        total[what] = total.get(what, 0) + max(0, end - max(start, until))
        until = max(until, end)

    return {what: round(total.get(what, 0), 1) for what in waited}


def stop(number, _):
    """A run in another thread can't be interrupted, but it ends without its Swan."""
    stopping.set()

    for pid in children_of(os.getpid()):
        try:
            os.kill(pid, signal.SIGKILL)
        except ProcessLookupError:
            pass

    sys.exit(128 + number)


class Turn:
    """A place in the line of docs/internals/checks.md. A long run goes to its end after each turn, so that others get in."""

    def __init__(self):
        self.guard = None
        self.taken = 0
        self.number = 0
        self.busy = 0
        self.leaving = False
        self.kept = []
        self.changed = threading.Condition()

    def take(self):
        started = time.time()
        # The guard holds the lock for as long as its program runs.
        self.guard = subprocess.Popen([REPOSITORY + "/build/guard", "300", "64", "sh", "-c", "echo; exec cat"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)

        if not select.select([self.guard.stdout], [], [], 1)[0]:
            print("waiting for another Swan check to end", file=sys.stderr, flush=True)

        if not self.guard.stdout.readline():
            print(self.guard.stderr.read().decode("utf-8", "replace"), file=sys.stderr)
            sys.exit(4)

        self.taken = time.time()
        waited["line"].append((started, self.taken))

    def is_over(self):
        return not self.guard or time.time() - self.taken > TURN_SECONDS

    def __enter__(self):
        with self.changed:
            self.changed.wait_for(lambda: not self.leaving)

            if stopping.is_set():
                sys.exit(1)

            if not self.is_over():
                self.busy += 1
                return

            self.leaving = True
            self.changed.wait_for(lambda: self.busy == 0)
            self.give_back()

        try:
            self.take()
            self.number += 1
            self.busy = 1
        finally:
            with self.changed:
                self.leaving = False
                self.changed.notify_all()

    def __exit__(self, *_):
        with self.changed:
            self.busy -= 1
            self.changed.notify_all()

    def give_back(self):
        for file in self.kept:
            file.close()

        self.kept = []

        if self.guard:
            self.guard.communicate()
            self.guard = None
            self.taken = 0

    def leave(self):
        with self.changed:
            if not self.busy and not self.leaving:
                self.give_back()

    def next(self):
        """The number of the turn in which a Swan that starts now can work."""
        with self.changed:
            return self.number + self.is_over()

    def keep(self, held):
        """Another command would take the places after each short check, and this one would have waited in line for a few seconds of work."""
        with self.changed:
            # A long check gets a new turn again and again, but its places go to the others in between.
            if self.is_over() or held[0].turn != self.number:
                return False

            self.kept += held
            return True

    def take_kept(self, count):
        with self.changed:
            if self.is_over() or len(self.kept) < count:
                return []

            held, self.kept = self.kept[:count], self.kept[count:]
            return held

    def run(self, session, act, *arguments):
        before = time.time()

        with self:
            session.until += time.time() - before  # Waiting for others doesn't count.
            return act(*arguments)


turn = Turn()


class Places:
    """The memory that all worktrees share for one kind of run. A run that is killed leaves its place, because the system ends its locks."""

    def __init__(self, kind):
        self.paths = ["%s/swan-debug-%s-%d.lock" % (os.confstr(65537), kind, i) for i in range(PLACES)]  # _CS_DARWIN_USER_TEMP_DIR
        self.used = 0
        self.freed = 0
        self.changed = threading.Lock()

    def take(self, memory, line=None):
        """A run with much memory needs all of them. They are always taken in the same order, so two of those can't wait for each other."""
        whole = memory > PLACE_MB
        count = PLACES if whole else 1
        held = []
        told = False
        started = time.time()

        while len(held) < count:
            kept = line.take_kept(count) if line else []

            if kept:
                held = kept
                break

            time.sleep(max(0, self.freed + 0.3 - time.time()))  # Another command that waits looks more often than this.
            left = self.paths[len(held):]

            for path in left[:1] if whole else left:
                file = open(path, "a")

                try:
                    fcntl.flock(file, fcntl.LOCK_EX | fcntl.LOCK_NB)
                    file.turn = line and line.next()
                    held.append(file)
                    break
                except BlockingIOError:
                    file.close()
            else:
                if stopping.is_set():
                    sys.exit(1)

                # Whoever has the places could be waiting for this turn.
                if line and not self.used:
                    line.leave()

                if not told and time.time() - started > 1:
                    print("waiting for another debug run to end, because they share their memory", file=sys.stderr, flush=True)
                    told = True

                looked = time.time()
                time.sleep(0.1)

                if not self.used:
                    waited["memory"].append((looked, time.time()))

        with self.changed:
            self.used += 1

        return held

    def free(self, held, line=None):
        with self.changed:
            self.used -= 1

        if not line or not line.keep(held):
            self.freed = time.time()

            for file in held:
                file.close()


places = {kind: Places(kind) for kind in ("check", "run")}


def usual_memory(project):
    return MOST_MB if is_large(project) else PLACE_MB


def say(event):
    try:
        print(json.dumps(event, ensure_ascii=False), flush=True)
    except BrokenPipeError:
        os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())  # Such as head, which has seen enough. The run still has to clean up.


class Log:
    """The file has every event. Its reader gets those that matter, and how many were left out."""

    def __init__(self, path, show):
        self.file = open(path, "ab", buffering=0)
        self.show = show
        self.left_out = collections.Counter()
        self.failed = collections.Counter()
        self.counts = collections.Counter()
        self.seq = 0
        self.extra = 0
        self.recent = collections.deque(maxlen=40)
        self.servers = []
        self.shown = collections.Counter()

    def heard(self, line, event):
        self.file.write(line)
        self.seq = event["seq"]
        self.extra = 0
        self.keep(event)

    def keep(self, event):
        kind = event["kind"]
        self.counts[kind] += 1

        if kind not in ("state.private", "app.call"):
            self.recent.append(event)

        if kind.startswith("process."):
            self.servers.append(event)

        same = kind, event.get("method")
        self.shown[same] += 1

        if kind == "input.received":
            self.shown.clear()

        if self.show == "all" or (self.show == "events" and self.shown[same] <= SAME and (kind not in QUIET or (not event["ok"] and kind not in QUESTIONS))):
            if len(event.get("changes", ())) > MOST_CHANGES:
                event = {**event, "changes": event["changes"][:MOST_CHANGES], "only_in_log": len(event["changes"]) - MOST_CHANGES}

            say(event)
        else:
            self.left_out[kind] += 1

            if not event["ok"]:
                self.failed[kind] += 1

    def add(self, kind, error=None, cause=None, show=False, **fields):
        self.extra += 1
        event = {"seq": round(self.seq + self.extra / 10000, 4), "t": None, "kind": kind, "cause": cause, "thread": "supervisor",
                 "source": None, "in": None, "ok": not error, "ms": None, "error": error, **fields}
        self.file.write(json.dumps(event, ensure_ascii=False).encode("utf-8", "replace") + b"\n")
        self.keep(event)

        if show and self.show == "none":
            say(event)

        return event


class Stream:
    """Takes all that Swan says right away. If nobody did, the pipe would be full at some time and Swan would stand still."""

    def __init__(self, source):
        self.source = source
        self.data = queue.SimpleQueue()
        self.ready, self.wake = os.pipe()
        self.thread = threading.Thread(target=self.pour, daemon=True)
        self.thread.start()

    def pour(self):
        data = True

        while data:
            data = os.read(self.source, 1 << 20)
            self.data.put(data)
            os.write(self.wake, b".")

    def fileno(self):
        return self.ready

    def read(self):
        """The next part, which is empty at the end."""
        os.read(self.ready, 1)

        return self.data.get()

    def close(self):
        self.thread.join()

        for file in (self.source, self.ready, self.wake):
            os.close(file)


class Session:
    def __init__(self, project, folder=None, source=REPOSITORY, timing=False, languages=("c",), show="none", seconds=600,
                 memory=None, hang=15, environment=None, log=None, without_server=None, keep=False, in_place=False, internet=False, line=None):
        memory = memory or usual_memory(project)
        self.options = {"project": os.path.realpath(project), "source": os.path.realpath(source), "timing": timing,
                        "languages": list(languages), "seconds": seconds, "memory": memory, "hang": hang, "without_server": missing_servers(source, languages) if without_server is None else list(without_server), "in_place": in_place, "internet": internet}
        self.program = build(self.options["source"], FAST if timing else CHECKED)
        os.makedirs(RUNS, exist_ok=True)
        self.run = os.path.realpath(folder or subprocess.check_output(["mktemp", "-d", RUNS + "/XXXXXX"], text=True).strip())
        part_from_swan(self.run)
        self.keep = keep
        self.home = self.run + "/home"
        self.project = self.run + "/project"
        self.limits = seconds, memory << 20, hang
        self.child = None
        self.family = {}
        self.others = []
        self.state = None
        self.state_cause = None
        self.timing = timing
        self.environment = {}
        self.events = []
        self.input_number = None
        self.peak = 0
        self.printed = b""
        self.last = {"do": None}
        self.tail = collections.deque(maxlen=60)
        self.said = None
        self.server = None
        self.errors_read = {}
        self.last_words = {}
        self.diagnostics = {}
        self.offered = {}  # What the last server can do.
        self.log = log or Log(self.run + "/events.jsonl", show)
        self.inputs = open(self.run + "/inputs.jsonl", "a")

        self.in_place = in_place
        self.lock = None
        self.places = places["check" if line else "run"]
        self.line = line
        self.held = self.places.take(memory, line)

        try:
            with line or contextlib.nullcontext():
                self.take_project()
                self.prepare_home()
        except BaseException:
            self.places.free(self.held)
            raise

        self.until = time.time() + seconds
        self.made = {folder: identity(folder) for folder in (self.run, self.home, self.run + "/project")}
        json.dump(self.options, open(self.run + "/run.json", "w"))
        lost = {"git": "the copy has none that is whole, so it can say something else there than in the project"} if not in_place and git_is_lost(self.options["project"], self.project) else {}
        self.log.add("run.created", **lost, folder=self.run, project=self.project, program=self.program, options=self.options,
                     not_recorded=open(self.program + "/not_recorded").read().split())

    def take_project(self):
        if self.in_place:
            self.project = self.options["project"]
        elif is_large(self.options["project"]):
            self.project, self.lock = kept_copy(self.options["project"])
        else:
            clone_project(self.options["project"], self.project)

    def prepare_home(self):
        data = self.home + "/Library/Application Support/Swan"
        os.makedirs(self.home + "/.swan", exist_ok=True)
        os.makedirs(data + "/Languages", exist_ok=True)
        os.makedirs(self.home + "/Library/Preferences", exist_ok=True)
        os.makedirs(self.run + "/tmp", exist_ok=True)

        with open(self.home + "/.swan/languages.toml", "w") as file:
            others = [name for name in self.options["languages"] if name not in self.options["without_server"]]
            file.write("languages = %s\n" % json.dumps(others))

            for name in self.options["without_server"]:
                file.write(self.own_language(name))

        wanted = set(self.options["languages"])
        built = self.program + "/grammars"

        for name in os.listdir(built):
            if name.rpartition("-")[0] in wanted:
                clone(built + "/" + name, data + "/Languages/" + name)

        if os.path.isdir(REPOSITORY + "/build/debug/servers"):
            clone(REPOSITORY + "/build/debug/servers", data + "/Servers")

            with open(data + "/Servers/checked", "w") as file:
                file.write("%d" % time.time())  # Every run would look for newer ones after a day.

        with open(self.home + "/.gitconfig", "w") as file:
            # The copies are other files to Git, which would otherwise read them all again for every question.
            file.write("[user]\n\tname = swan-debug\n\temail = debug@example.com\n[core]\n\tcheckStat = minimal\n\ttrustctime = false\n")

    def own_language(self, name):
        """An entry like Swan's, but without a server, which would be downloaded."""
        text = open(self.program + "/recipes/languages.toml").read()
        section = re.search(r"^\[language\.%s\]\n(?:(?!\[).*\n)*" % re.escape(name), text, re.M).group()
        shutil.copytree(self.program + "/recipes/queries/" + name, self.home + "/.swan/queries/" + name)

        return re.sub(r"^server = .*\n", "", section, flags=re.M)

    def start(self, paths=(), environment=None, answers=()):
        opened = [self.resolve(path) for path in paths]
        self.environment.update(environment or {})
        real = os.path.expanduser("~")
        self.surroundings = {"PATH": os.environ["PATH"], "SHELL": "/bin/sh", "HOME": self.home, "CFFIXED_USER_HOME": self.home, "LANG": "en_US.UTF-8",
                      "TMPDIR": self.run + "/tmp", "GIT_CONFIG_NOSYSTEM": "1", **UNWATCHED,
                      # One file for each core would take more memory than a check may use.
                      "CLANGD_FLAGS": "-j=4",
                      "RUSTUP_HOME": os.environ.get("RUSTUP_HOME", real + "/.rustup"), **self.environment}
        ours, theirs = os.pipe()
        self.stops = self.log.counts["run.stopped"]
        self.family = {}
        self.server = None
        self.child = subprocess.Popen(
            [*self.walls(), "/bin/sh", "-c", 'exec "$0" "$@" 3>&%d' % theirs, self.program + "/swan-debug", self.home, self.program, str(int(self.log.seq)),
             "timing" if self.timing else "all", str(self.limits[2])],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, bufsize=0, pass_fds=[theirs], env=self.surroundings,
            cwd=self.home)
        os.close(theirs)
        self.reader = Stream(ours)
        self.buffer = b""

        if self.last["do"] != "kill" and self.last["do"] != "restart":
            self.last = {"do": "start", "paths": list(paths), "environment": environment or {}}
            self.inputs.write("".join(json.dumps(line) + "\n" for line in [self.last] + [{"do": "answer", "text": answer} for answer in answers]))
            self.inputs.flush()

        self.send({"paths": opened})

        return self.wait_done(answers)

    def walls(self):
        """What the system allows Swan, Git, a server or a script, so that a mistake in one of them can't change anything of the user. The last
        rule that fits is the one that counts."""
        name = lambda kind, *names: " ".join("(%s %s)" % (kind, json.dumps(name, ensure_ascii=False)) for name in names)
        services = ["com.apple.FSEvents", "com.apple.system.opendirectoryd.libinfo"]
        network = "(deny network*)"

        if self.options["internet"]:
            services += ["com.apple.SystemConfiguration.configd", "com.apple.trustd", "com.apple.trustd.agent"]
            network = "(deny network-outbound (remote unix-socket))(allow network-outbound (remote unix-socket %s))" % name("literal", "/private/var/run/mDNSResponder")

        rules = [
            "(version 1)(allow default)",
            "(deny mach-lookup)(allow mach-lookup %s %s)" % (name("global-name", *services), name("xpc-service-name", "com.apple.MTLCompilerService")),
            "(deny appleevent-send)(deny lsopen)(deny job-creation)(deny distributed-notification-post)(deny user-preference-write)",
            "(deny signal)(allow signal (target same-sandbox))",
            network,
            # Swan puts its unfinished downloads, and what goes through a filter, into the folder of the system.
            '(deny file-write*)(allow file-write* %s (regex #"^/private/var/folders/[^/]+/[^/]+/T/swan-[A-Za-z0-9][A-Za-z0-9][A-Za-z0-9][A-Za-z0-9][A-Za-z0-9][A-Za-z0-9](/|$)"))' % name("literal", "/dev/null", "/dev/zero", "/dev/dtracehelper", "/dev/stdout", "/dev/stderr"),
            "(allow file-write* %s)" % name("subpath", "/dev/fd", self.run, *([] if self.in_place else [self.project])),
        ]

        return ["/usr/bin/sandbox-exec", "-p", "".join(rules)]

    def resolve(self, path):
        path = path.replace("$PROJECT", self.project).replace("$HOME", self.home).replace("$RUN", self.run)

        return path if path.startswith("/") or not path else os.path.normpath(self.project + "/" + path)

    def send(self, message):
        try:
            self.child.stdin.write(json.dumps(message, ensure_ascii=False).encode("utf-8", "surrogateescape") + b"\n")
        except BrokenPipeError:
            pass  # How it ended is found while waiting.

    def do(self, message, answers=()):
        """Sends one input and waits until Swan is done with it. Returns the event that says how it went."""
        self.inputs.write(json.dumps(message) + "\n")

        for answer in answers:
            self.inputs.write(json.dumps({"do": "answer", "text": answer}) + "\n")

        self.inputs.flush()
        self.last = message
        self.said = None
        what = message.get("do")

        try:
            if not isinstance(message.get("paths", []), list):
                raise TypeError("paths has to be a list")
            elif what in ("kill", "restart"):
                return self.restart(message, answers)
            elif not self.child:
                return self.not_done("Swan has quit")
            elif what == "quit":
                return self.quit(answers)
            elif what == "write":
                return self.write(message, answers)
            elif what == "shell":
                return self.shell(message, answers)
            elif what == "signal":
                return self.send_signal(message, answers)
            elif what == "wait":
                return self.wait_event(message)

            self.send(self.resolved(message))
        except KeyError as error:
            return self.not_done("it needs %s" % error)
        except (AttributeError, TypeError, ValueError, OSError) as error:
            return self.not_done(str(error))

        return self.wait_done(answers)

    def not_done(self, why):
        return self.log.add("input.done", {"code": "failed", "message": why}, input=None, do=self.last.get("do"), settled=True)

    def resolved(self, message):
        what = message.get("do")
        message = dict(message)

        for name in ("path", "to"):
            if isinstance(message.get(name), str):
                message[name] = self.resolve(message[name])

        if what in ("open", "drop") and "paths" in message:
            message["paths"] = [self.resolve(path) for path in message["paths"]]

        if what in ("ask", "say", "stand_in"):
            message = json.loads(json.dumps(message).replace("$PROJECT", self.project))

        return message

    def write(self, message, answers):
        path = os.path.realpath(self.resolve(message["path"]))
        data = base64.b64decode(message["base64"]) if "base64" in message else message.get("text", "").encode()

        if self.in_place or not path.startswith((self.project + "/", self.run + "/")):
            raise ValueError("%s isn't a part of this run" % path)

        start = time.time()

        try:
            os.makedirs(os.path.dirname(path), exist_ok=True)

            with open(path, "wb") as file:
                file.write(data)
        except OSError as error:
            return self.not_done(str(error))

        return self.after_others(None, answers, start, path=path, bytes=len(data))

    def shell(self, message, answers):
        """What another program does meanwhile. It can go on in the background until the run ends."""
        start = time.time()
        self.events = []
        self.answers = list(answers)
        environment = {**self.surroundings, "PROJECT": self.project}
        # All that it starts ends with this pipe, also if the supervisor is killed.
        script = 'exec 3<&0 </dev/null; ({ cat <&3; kill -KILL 0; } >/dev/null 2>&1 &); exec 3<&-; exec /bin/sh -c "$1"'

        with tempfile.TemporaryFile() as output:
            other = subprocess.Popen([*self.walls(), "/bin/sh", "-c", script, "sh", message["run"]], cwd=self.project, stdin=subprocess.PIPE,
                                     stdout=output, stderr=subprocess.STDOUT, start_new_session=True, env=environment)
            self.others.append(other)

            while other.poll() is None and time.time() - start < SHELL_SECONDS and self.child:
                self.listen(0.02)

            late = other.poll() is None

            if late:
                self.end_other(other)

            output.seek(0)
            text = output.read()[-4000:].decode("utf-8", "replace")

        why = "it was stopped after %d seconds" % SHELL_SECONDS if late else "it exited with %d" % other.returncode
        error = {"code": "failed", "message": why} if other.returncode else None

        return self.after_others(error, self.answers, start, run=message["run"], exit=other.returncode, output=text)

    def send_signal(self, message, answers):
        """The walls keep a script from every process but its own, so this is the only way to stop Swan or its server from outside."""
        start = time.time()
        process = {"swan": self.child.pid, "server": self.server}.get(message["to"])
        number = getattr(signal, "SIG" + message["name"], None)

        if not process or not number or process == self.server and (process not in self.family or born(process) != self.family[process]):
            raise ValueError("it needs a name such as KILL, and swan or a running server")

        self.events = []
        os.kill(process, number)
        self.listen(0.02)

        return self.after_others(None, answers, start, to=message["to"], signal=message["name"])

    def end_other(self, other):
        other.stdin.close()

        try:
            other.wait(2)
        except subprocess.TimeoutExpired:
            os.killpg(other.pid, signal.SIGKILL)  # It has stopped what listens to the pipe. Its group is still its own until it is waited for.
            other.wait()

    def after_others(self, error, answers, start, **fields):
        self.log.add("outside.ran", error, ran_ms=round((time.time() - start) * 1000), **fields)

        if not self.child:
            return self.not_done("Swan has quit")

        before = self.events if "run" in fields else []
        self.send({"do": "settle", "least": 0.7})
        done = self.wait_done(answers)
        self.events = before + self.events

        if error:
            done.update(ok=False, error=error)

        return done

    def wait_event(self, message):
        end = time.time() + message.get("seconds", 20)
        wanted = message.get("with", {})
        old = list(self.events)

        while True:
            for event in old + self.events:
                if event["kind"] == message["kind"] and all(event.get(name) == value for name, value in wanted.items()):
                    return {"ok": True, "found": event}

            if time.time() > end:
                return self.log.add("wait.failed", {"code": "timeout", "message": "%s didn't come" % message["kind"]})

            if not self.child:
                return self.not_done("Swan has quit")

            self.send({"do": "settle", "least": 0.2})
            self.wait_done()
            old += self.events

    def restart(self, message, answers=()):
        if message["do"] == "kill":
            self.log.add("run.killed_on_purpose")
            self.stop_child()
        elif self.child:
            self.quit(answers)

            if self.child:
                return self.not_done("Swan didn't quit")

        self.state = None

        return self.start(message.get("paths", ()), message.get("environment"), answers if message["do"] == "kill" else ())

    def quit(self, answers=()):
        """Swan goes on if an answer says so."""
        if not self.child:
            return self.not_done("Swan has quit")

        self.send({"do": "quit"})

        return self.wait_done(answers)

    def close(self):
        self.stop_child()

        for other in self.others:
            if not other.stdin.closed:
                self.end_other(other)

        self.log.add("run.ended", events=sum(self.log.counts.values()), peak_memory_mb=self.peak >> 20)
        self.inputs.close()

        if self.lock:
            self.lock.close()

        if not self.keep:
            self.remove_made()

        if self.held:
            self.places.free(self.held, self.line)
            self.held = []

    def remove_made(self):
        """Only the folders that this run has made. A script can have put others in their places, and those stay."""
        still = lambda folder: self.made[folder] and identity(self.run) == self.made[self.run] and identity(folder) == self.made[folder]

        if still(self.run + "/project"):
            remove(self.run + "/project")

        for name in os.listdir(self.home) if still(self.home) else ():
            if not name.endswith(".errors"):
                remove(self.home + "/" + name)

    def stop_child(self):
        if self.child:
            self.meet_family()
            self.child.kill()
            self.child.wait()
            self.end_family()
            self.reader.close()
            self.child.stdin.close()
            self.child.stdout.close()
            self.child = None

    def meet_family(self):
        self.family.update((pid, born(pid)) for pid in children_of(self.child.pid))

    def end_family(self):
        """What Swan started. A server that stands still doesn't notice that Swan is gone."""
        for pid, start in self.family.items():
            if start and born(pid) == start:
                os.kill(pid, signal.SIGKILL)

    def wait_done(self, answers=()):
        """Reads events until the input is done."""
        self.events = []
        answers = list(answers)
        self.done = None
        self.answers = answers

        while self.done is None:
            if not self.listen(0.2):
                return {"ok": True, "do": "quit"}

        end = time.time() + 10

        while self.done.get("quits") and self.listen(0.1):
            if time.time() > end:
                self.fail("hang", "it didn't end within 10 seconds", stacks=stack_of(self.child.pid))

        return self.done

    def listen(self, seconds):
        """Returns False once the child has left as it should."""
        if stopping.is_set():
            sys.exit(1)

        ready, _, _ = select.select([self.reader, self.child.stdout], [], [], seconds)

        if self.child.stdout in ready:
            data = os.read(self.child.stdout.fileno(), 1 << 16)
            self.printed += data
            lines = self.printed.split(b"\n")
            self.printed = lines.pop()

            for line in lines:
                self.print_line(line.decode("utf-8", "replace"))

        if self.reader in ready:
            data = self.reader.read()

            if data:
                lines = (self.buffer + data).split(b"\n")
                self.buffer = lines.pop()

                for line in lines:
                    self.hear(line)
            else:
                return self.child_ended()

        self.watch_limits()

        return True

    def print_line(self, text):
        if WALLED.search(text):
            return

        self.tail.append(text)

        if (not self.said or self.said.startswith("swan: ")) and re.search(r"Assertion failed|runtime error:|ERROR: AddressSanitizer|out of memory|^swan: |\*\*\* Terminating app", text):
            self.said = text

        self.log.add("log.printed", text=text)

    def hear(self, line):
        if not line:
            return

        try:
            event = json.loads(line)
        except ValueError:
            self.log.add("run.broken_line", {"code": "half_written", "message": "it ended in the middle of an event"},
                         text=line.decode("utf-8", "replace")[-2000:])
            return

        if "stopped" in event:
            self.explain(event["stopped"], event["signal"])

        if event["kind"] == "state.full":
            self.see_state(event)
            return

        self.log.heard(line + b"\n", event)
        self.events.append(event)
        kind = event["kind"]

        if kind == "input.done":
            self.done = event
            self.read_server_errors()
        elif kind == "process.started":
            self.meet_family()
            self.server = event["pid"] if event["pid"] in self.family else None
        elif kind == "process.ended":
            self.read_server_errors(event["process"])
        elif kind == "server.received" and event["method"] == "textDocument/publishDiagnostics" and "body" in event:
            self.diagnostics[event["body"]["params"]["uri"]] = event["body"]["params"]["diagnostics"]
        elif kind == "server.received" and event["answers"] == "initialize" and "body" in event:
            self.offered = (event["body"].get("result") or {}).get("capabilities", {})
        elif kind == "dialog.ask":
            self.answer(event)
        elif kind == "run.started" and not event["ok"]:
            self.fail("not_isolated", event["error"]["message"])

    def answer(self, event):
        if not self.answers:
            self.fail("unanswered", "Swan asked something that no input answers: %s" % event["title"], question=event["title"],
                      detail=event["detail"], buttons=event["buttons"])

        text = self.answers.pop(0)
        self.send({"do": "answer", "text": self.resolve(text) if event["title"] in ("open", "save") and text else text})

    def see_state(self, event):
        new = {name: value for name, value in event.items() if name not in
               ("seq", "t", "kind", "cause", "thread", "source", "in", "ok", "ms", "error")}
        old, self.state = self.state, new

        if old is None:
            self.log.add("state.first", cause=event["cause"], state={name: value for name, value in new.items() if name != "private"})
            return

        for kind, before, after in (("state.changed", {**old, "private": None}, {**new, "private": None}),
                                    ("state.private", old["private"], new["private"])):
            changes = changes_between(before, after)

            if changes:
                self.events.append(self.log.add(kind, cause=event["cause"], count=len(changes), changes=changes))

    def read_server_errors(self, ended=None):
        for name in sorted(os.listdir(self.home)) if os.path.isdir(self.home) else ():
            if re.fullmatch(r"server-\d+\.errors", name):
                with open(self.home + "/" + name, "rb") as file:
                    file.seek(self.errors_read.get(name, 0))
                    data = file.read(1 << 16)
                    self.errors_read[name] = file.tell()

                number = int(re.sub(r"\D", "", name))

                if data:
                    self.last_words[number] = (self.last_words.get(number, b"") + data)[-1500:]
                    self.log.add("server.printed", process=number, text=data.decode("utf-8", "replace"))

        if ended in self.last_words:
            self.log.add("server.last_words", process=ended, text=self.last_words[ended].decode("utf-8", "replace"))

    def watch_limits(self):
        if not self.child:
            return

        self.meet_family()
        ours = [self.child.pid] + [other.pid for other in self.others if other.poll() is None]
        each = {pid: usage_of(pid)[0] for one in ours for pid in [one] + children_of(one)}
        own = sum(each.values())
        self.peak = max(self.peak, own)

        if own > self.limits[1]:
            more = ", and --memory can give it up to %d MB" % MOST_MB if self.limits[1] >> 20 < MOST_MB else ""
            self.fail("memory", "it, its servers and the scripts used %d MB of the %d MB that they may have%s" % (own >> 20, self.limits[1] >> 20, more),
                      megabytes={name_of(pid): bytes >> 20 for pid, bytes in each.items()}, stacks=stack_of(self.child.pid))

        if time.time() > self.until:
            self.fail("time", "it took more than %d seconds" % self.limits[0], stacks=stack_of(self.child.pid))

    def child_ended(self):
        self.child.stdin.close()
        status = self.child.wait()
        self.end_family()
        rest = self.child.stdout.read()

        for line in (self.printed + rest).splitlines():
            self.print_line(line.decode("utf-8", "replace"))

        self.printed = b""

        if self.buffer:
            self.hear(self.buffer)

        self.reader.close()
        self.child.stdout.close()
        self.child = None

        if status < 0:
            self.fail("killed", "signal %d (%s) ended it" % (-status, signal.Signals(-status).name), signal=-status)
        elif status != 0 or self.log.counts["run.stopped"] == self.stops:
            self.fail("exit", "it exited with %d before it was told to" % status, exit=status)

        return False

    def explain(self, code, number):
        """It stands still and waits to be looked at."""
        stacks = stack_of(self.child.pid)
        os.set_blocking(self.child.stdout.fileno(), False)
        self.printed += self.child.stdout.read() or b""

        for line in self.printed.splitlines():
            self.print_line(line.decode("utf-8", "replace"))

        self.printed = b""
        main = next((thread["frames"] for thread in stacks if thread["thread"] == "main"), [])
        crashed = next((thread["frames"] for thread in stacks if thread.get("crashed")), main)
        place = next((frame for frame in crashed if frame["in"] == "swan-debug" and frame["at"]), {})

        if code == "hang":
            message = "the main thread didn't come back for %g seconds" % self.limits[2]
        else:
            # Swan also prints what the user should know, which is no reason unless it gave up itself.
            told = self.said and (number == signal.SIGABRT or not self.said.startswith("swan: "))
            message = self.said if told else "signal %d (%s)" % (number, signal.Signals(number).name)

        self.fail(code, message, signal=number or None, at=place.get("at"), function=place.get("function"), stacks=stacks, printed=list(self.tail)[-60:])

    def keep_project(self):
        """A project that was only made for this run is gone later, and the replay needs it."""
        project, kept = self.options["project"], self.run + "/original"

        if project.startswith(os.path.realpath(RUNS)) and not os.path.exists(kept):
            clone_project(project, kept)
            self.options["project"] = kept
            json.dump(self.options, open(self.run + "/run.json", "w"))

    def fail(self, code, message, **fields):
        if stopping.is_set():
            sys.exit(1)

        recent = [{name: value for name, value in event.items() if name in ("seq", "kind", "in", "source", "error", "path", "do", "input", "method", "function")}
                  for event in list(self.log.recent)[-20:]]
        self.stop_child()
        self.keep_project()
        failure = self.log.add("run.failed", {"code": code, "message": message}, last_input=self.last, recent_events=recent, log=self.run + "/events.jsonl", **fields)

        raise Failed(failure)
