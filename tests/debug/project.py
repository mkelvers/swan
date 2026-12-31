import itertools, os, random, re, subprocess, unicodedata

from session import GIT, is_large, language_of_script, languages_of

HIDDEN = {".git", ".svn", ".hg", ".jj", ".sl", ".repo", "CVS", ".DS_Store", "Thumbs.db"}
MB = 1 << 20


def text_of(data):
    return data[3:] if data.startswith(b"\xef\xbb\xbf") else data


def is_text(data):
    """Swan refuses UTF-16."""
    return b"\0" not in data[:8000] and not data.startswith((b"\xff\xfe", b"\xfe\xff"))


def lines_in(data):
    *lines, last = text_of(data).split(b"\n")

    return [line[:-1] if line.endswith(b"\r") else line for line in lines] + ([last] if last else [])


ALONE = "\x80-\x9f\xad\u061c\u200b\u200e\u200f\u2028-\u202e\u2060-\u206f\ufeff\ufff0-\ufffb\U00013430-\U0001343f" \
        "\U0001bca0-\U0001bca3\U0001d173-\U0001d17a\U000e0000-\U000e001f\U000e0080-\U000e00ff\U000e01f0-\U000e0fff"
ATTACHED = "\u034f\u17b4\u17b5\u200c\u200d\ufe00-\ufe0f\U000e0020-\U000e007f\U000e0100-\U000e01ef"
LEADING, VOWELS, TRAILING = "\u1100-\u115f\ua960-\ua97c", "\u1160-\u11a7\ud7b0-\ud7c6", "\u11a8-\u11ff\ud7cb-\ud7fb"
WITHOUT_TRAILING = "".join(map(chr, range(0xAC00, 0xD7A4, 28)))
FILLERS = "(?<![%s])\u115f+(?:\u1160+(?![%s])|(?![%s\uac00-\ud7a3]))|(?<![%s])\u1160+(?![%s])" % (
    LEADING, VOWELS + TRAILING, LEADING + VOWELS, LEADING + VOWELS + WITHOUT_TRAILING, VOWELS + TRAILING)
CUT = "\udfff"
# Python doesn't know the newest characters or which spacing marks join, so only Swan can say if there is a sign.
DOUBTFUL = "\udffe"
# What belongs to a character before it is only a group of its own after one that nothing can join.
INVISIBLE = re.compile("([%s])|(?:(?<![^\0-\x1f\x7f\u180e%s%s])[%s]|[\u3164\uffa0\ufffc]|%s)[%s]*" % (ALONE, ALONE, CUT, ATTACHED, FILLERS, ATTACHED))
LONG = re.compile("[^\0-\x1f\x7f\u180e%s%s]?[%s]{31,}" % (ALONE, ATTACHED, ATTACHED))
MARKS = "\u0300-\u036f\u0483-\u0489\u1ab0-\u1add\u1ae0-\u1aeb\u1dc0-\u1dff\u20d0-\u20f0\ufe20-\ufe2f"
GROUP = re.compile("[^\0-\x1f\x7f\u180e%s%s%s%s]?[%s%s]+" % (ALONE, CUT, ATTACHED, MARKS, ATTACHED, MARKS))
OTHERS_THAT_JOIN = "\u0e33\u0eb3\uff9e\uff9f\U0001f3fb\U0001f3fc\U0001f3fd\U0001f3fe\U0001f3ff"
JOINS_NEXT = re.compile("[\u0600-\u0605\u06dd\u070f\u0890\u0891\u08e2\u0d4e\U000110bd\U000110cd\U000111c2\U000111c3\U000113d1\U0001193f\U00011941\U00011a84-\U00011a89\U00011d46\U00011f02]")
LATIN = "\xa0-\xa8\xaa-\xac\xaf-\u034e\u0350-\u058f\u1ab0-\u1aff\u1dc0-\u1fff\u20d0-\u20ff\ufe20-\ufe2f"


def follows_one_that_joins(found):
    return JOINS_NEXT.match(found.string[found.start() - 1:found.start()])


def mark_stray(found):
    first, *rest = found[0]
    keycap = "\ufe00-\ufe0f" if first in "#*0123456789" else ""
    useless = re.sub("[%s\u034f\u17b4\u17b5%s]" % (MARKS, keycap), "", "".join(rest))
    before_other_script = re.compile("[^\0-\x9f\xad%s]" % LATIN).match(found.string, found.end())
    stray = useless and re.match("[ -~%s]" % LATIN, first) and not before_other_script and not follows_one_that_joins(found)

    return found[0] + "\u2b1a" * bool(stray)


def cut(found):
    """Swan reads no more than 128 bytes for one group."""
    parts, size = [""], 0

    for letter in found[0]:
        size += len(letter.encode())

        if size > 128:
            parts.append("")
            size = len(letter.encode())

        parts[-1] += letter

    return CUT.join(parts)


def sign(found):
    after = found.string[found.end():found.end() + 1]
    category = unicodedata.category(after) if after else ""

    if not found[1]:
        if category in ("Mn", "Me") or after and after in OTHERS_THAT_JOIN or follows_one_that_joins(found):
            return found[0]

        if category in ("Mc", "Cn"):
            return DOUBTFUL

    return "\u2424" if found[0] in "\x85\u2028\u2029" else "\u2b1a"


def with_pictures(text):
    text = INVISIBLE.sub(sign, GROUP.sub(mark_stray, LONG.sub(cut, text))).replace(CUT, "")

    return "".join("\u2421" if c == "\x7f" else chr(0x2400 + ord(c)) if c < " " and c != "\t" else c for c in text)


def shown(data):
    """Swan shows one sign for each byte that isn't UTF-8, and pictures for characters that a font has nothing for."""
    text = re.sub("[\udc80-\udcff]", "\ufffd", data.decode("utf-8", "surrogateescape"))

    return with_pictures(text)


def first_difference(one, other):
    length = min(len(one), len(other))
    at = next((i for i in range(length) if one[i] != other[i]), length)

    return at


class Project:
    """The checks share it, so nothing here may change the project."""

    def __init__(self, folder, options, files=10, seed=1, case=None):
        self.folder = os.path.realpath(folder)
        self.options = options
        self.seed = seed
        self.case = case
        self.languages = languages_of(options["source"])
        self.in_git = bool(os.path.exists(self.folder + "/.git") and git(self.folder, "rev-parse", "--verify", "-q", "HEAD"))
        self.files = self.choose(files)
        self.changed, self.to_change = [], []

        if self.in_git:
            entries = names_in(git(self.folder, "status", "--porcelain=v2", "-z", "--untracked-files=no", "--no-renames", "--ignore-submodules"))
            touched = {entry.split(" ", 8 if entry[0] == "1" else 10)[-1]: entry[2:4] for entry in entries if entry[:1] in ("1", "u")}
            # A new file has no old text. Git also lists one whose name another has here, because the disk doesn't tell
            # upper case from lower.
            names = [name for name, state in touched.items() if "M" in state and "A" not in state and "U" not in state
                     and self.is_text(name) and os.path.basename(name) in os.listdir(os.path.dirname(self.path(name)))]
            random.Random(seed).shuffle(names)
            self.changed = names[:4]
            tracked = set(names_in(git(self.folder, "ls-files", "-z")))
            self.to_change = [name for name in self.files if name in tracked and name not in touched][:3]

    def path(self, name):
        return os.path.join(self.folder, name)

    def same_language(self, name, limit):
        wanted = self.language(name)
        names = names_in(git(self.folder, "ls-files", "-z")) if self.in_git else os.listdir(self.folder)

        return itertools.islice((other for other in names if self.language(other) == wanted and self.is_text(other)), limit)

    def small(self, folder):
        """For the checks that change files. Returns itself if the whole project is small enough to copy."""
        if not is_large(self.folder):
            return self

        names = [name for name in dict.fromkeys(self.files + self.changed + [".gitattributes", ".gitignore"]) if os.path.isfile(self.path(name))]
        old = {name: git(self.folder, "cat-file", "blob", "HEAD:" + name) for name in names} if self.in_git else {}
        now = {name: open(self.path(name), "rb").read() for name in names}

        def write(texts):
            for name, data in texts.items():
                os.makedirs(os.path.dirname(os.path.join(folder, name)), exist_ok=True)

                with open(os.path.join(folder, name), "wb") as file:
                    file.write(data)

        write({name: data for name, data in old.items() if data})

        if self.in_git:
            for arguments in (["init", "-q"], ["add", "-A", "-f"], ["-c", "user.name=swan-debug", "-c", "user.email=debug@example.com", "commit", "-q", "-m", "first"]):
                git(folder, *arguments)

        write(now)
        small = Project(folder, self.options, files=len(self.files), seed=self.seed, case=self.case)
        small.files = self.files

        return small

    def is_text(self, name):
        path = self.path(name)

        if os.path.islink(path) or not os.path.isfile(path) or not os.access(path, os.R_OK):
            return False

        with open(path, "rb") as file:
            return is_text(file.read(8000))

    def choose(self, limit):
        """Those that are likely to be hard: the biggest, the longest line, damaged, mixed line endings, and some of each language."""
        names = names_in(git(self.folder, "ls-files", "-z", "-co", "--exclude-standard")) if self.in_git else [
            os.path.relpath(os.path.join(root, name), self.folder) for root, folders, files in os.walk(self.folder) for name in files]
        sizes = {}

        for name in names:
            path = self.path(name)

            if not os.path.islink(path) and os.path.isfile(path) and os.access(path, os.R_OK) and not set(name.split("/")) & HIDDEN and name.isprintable():
                sizes[name] = os.path.getsize(path)

        order = lambda name: (-sizes[name], name)
        self.largest = sorted((name for name in sizes if sizes[name] < 16 * MB), key=order)[:20]
        self.largest = [name for name in self.largest if self.is_text(name)][:1]
        big = sorted((name for name in sizes if sizes[name] < 4 * MB), key=order)  # With checks for memory mistakes, larger files take minutes.
        pool = sorted(name for name in big if sizes[name])
        random.Random(self.seed).shuffle(pool)
        texts = {}

        for name in dict.fromkeys(big[:20] + pool[:1500]):
            data = open(self.path(name), "rb").read()

            if is_text(data):
                texts[name] = data

        chosen = []

        def add(names, count):
            for name in names:
                if count and name in texts and name not in chosen:
                    chosen.append(name)
                    count -= 1

        add(big, 1)
        add(sorted(texts, key=lambda name: -max(map(len, texts[name].split(b"\n")))), 1)
        add([name for name in texts if not is_utf8(texts[name])], 1)
        add([name for name in texts if 0 < texts[name].count(b"\r\n") != texts[name].count(b"\n")], 1)
        add([name for name in texts if not texts[name].isascii() and is_utf8(texts[name])], 1)
        kinds = {}

        for name in sorted(texts, key=lambda name: -sizes[name]):
            kinds.setdefault(self.language(name), []).append(name)

        for wanted in range(3):
            for language, names in sorted(kinds.items(), key=lambda item: item[0] or "~"):
                if len(names) > wanted:
                    add([names[len(names) * wanted // 3]], 1)

        return chosen[:limit]

    def language(self, name):
        base = os.path.basename(name)
        found = next((language for language, details in self.languages.items() for pattern in details["files"]
                      if (base.endswith(pattern[1:]) if pattern.startswith("*") else base == pattern)), None)
        found = found or language_of_script(self.languages, self.path(name))

        return "objc" if found == "c" and base.endswith(".h") and "objc" in self.options["languages"] else found


def git(folder, *arguments, data=None, environment=None, copy=False):
    # Without both options, even a question would write to the index of the project. With the second one off, git diff
    # also lists files that are the same, so a copy keeps it on.
    return subprocess.run([GIT, "--no-optional-locks", "-c", "diff.autoRefreshIndex=%s" % str(copy).lower(), "-C", folder, *arguments], input=data, stdout=subprocess.PIPE,
                          stderr=subprocess.DEVNULL, env=environment or os.environ).stdout


def names_in(output):
    return [name for name in output.decode("utf-8", "surrogateescape").split("\0") if name]


def is_utf8(data):
    try:
        data.decode()
        return True
    except UnicodeDecodeError:
        return False


def size_of(value):
    return {"count": len(value)} if isinstance(value, (list, dict, bytes)) else value


def character_start(text, at):
    while 0 < at < len(text) and text[at] & 0xC0 == 0x80:
        at -= 1

    return at - 1 if 0 < at < len(text) and text[at - 1:at + 1] == b"\r\n" else at


def columns_of(line, tab_width):
    if b"\t" not in line:
        return range(len(line) + 1)

    columns = [0]

    for byte in line:
        columns.append(columns[-1] + (tab_width - columns[-1] % tab_width if byte == 9 else 1))

    return columns
