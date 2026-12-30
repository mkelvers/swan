#include "test.h"

#include "git/committed.h"
#include "git/comparison.h"
#include "git/git.h"
#include "git/lines.h"
#include "sidebar/tracking.h"

#include <limits.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

static char folder[PATH_MAX];

static const char *in_folder(const char *name) {
    static char paths[4][PATH_MAX];
    static int next;
    char *path = paths[next++ % 4];
    snprintf(path, PATH_MAX, "%s/%s", folder, name);

    return path;
}

static void write_text(const char *name, const char *text) {
    char parent[PATH_MAX];
    snprintf(parent, sizeof parent, "%s", in_folder(name));
    *strrchr(parent, '/') = 0;
    CHECK(platform_make_folder(parent));
    FILE *file = fopen(in_folder(name), "wb");
    CHECK(file && fputs(text, file) >= 0 && fclose(file) == 0);
}

static void git(const char *name, const char *const *arguments) {
    const char *all[24] = {"git", "-C", in_folder(name), "-c", "user.name=test", "-c", "user.email=test@example.com",
                           "-c", "commit.gpgsign=false", "-c", "protocol.file.allow=always"};

    for (int i = 11; *arguments; i++) {
        all[i] = *arguments++;
    }

    CHECK(platform_run(all));
}

#define GIT(name, ...) git(name, (const char *const[]){__VA_ARGS__, NULL})

static size_t row_of(const Tree *tree, const char *path) {
    for (size_t i = 0; i < tree->count; i++) {
        if (strcmp(tree->rows[i].path, path) == 0) {
            return i;
        }
    }

    CHECK(!"listed");

    return 0;
}

static Tree open_all(const char *name, const char *const *folders) {
    Tree tree = {0};
    char error[ERROR_LIMIT];
    CHECK(tree_read(&tree, in_folder(name), error));

    while (folders && *folders) {
        CHECK(tree_open(&tree, row_of(&tree, in_folder(*folders++)), error));
    }

    track_rows(&tree, in_folder(name));

    return tree;
}

#define OPEN(name, ...) open_all(name, (const char *const[]){__VA_ARGS__, NULL})

static bool is_ignored(const Tree *tree, const char *name) {
    return tree->rows[row_of(tree, in_folder(name))].ignored;
}

static void test_rules(void) {
    write_text("one/.gitignore", "/out\n/mixed\n*.tmp\n!kept.tmp\n\\[a].c\na\\*.c\n");
    write_text("one/out/deep/a.c", "");
    write_text("one/mixed/tracked.c", "");
    write_text("one/mixed/other.c", "");
    write_text("one/src/.gitignore", "*.o\n");
    write_text("one/src/a.o", "");
    write_text("one/src/a.c", "");
    write_text("one/a.o", "");
    write_text("one/a.tmp", "");
    write_text("one/kept.tmp", "");
    write_text("one/by exclude", "");
    write_text("one/by global", "");
    write_text("one/tracked.tmp", "");
    write_text("one/line\nbreak ærø 漢字.tmp", "");
    write_text("one/:(top)odd.tmp", "");
    write_text("one/[a].c", "");
    write_text("one/a*.c", "");
    write_text(".config/git/ignore", "by global\n");
    GIT("one", "init", "--quiet");
    write_text("one/.git/info/exclude", "by exclude\n");
    GIT("one", "add", "--force", "tracked.tmp", "mixed/tracked.c");

    Tree tree = OPEN("one", "one/out", "one/out/deep", "one/mixed", "one/src");
    CHECK(is_ignored(&tree, "one/out") && is_ignored(&tree, "one/out/deep") && is_ignored(&tree, "one/out/deep/a.c"));
    CHECK(!is_ignored(&tree, "one/mixed") && !is_ignored(&tree, "one/mixed/tracked.c"));
    CHECK(is_ignored(&tree, "one/mixed/other.c"));
    CHECK(is_ignored(&tree, "one/src/a.o") && !is_ignored(&tree, "one/src/a.c") && !is_ignored(&tree, "one/a.o"));
    CHECK(is_ignored(&tree, "one/a.tmp") && !is_ignored(&tree, "one/kept.tmp"));
    CHECK(!is_ignored(&tree, "one/tracked.tmp"));
    CHECK(is_ignored(&tree, "one/by exclude") && is_ignored(&tree, "one/by global"));
    CHECK(is_ignored(&tree, "one/line\nbreak ærø 漢字.tmp") && is_ignored(&tree, "one/:(top)odd.tmp"));
    CHECK(is_ignored(&tree, "one/[a].c") && is_ignored(&tree, "one/a*.c"));

    // Other rules, with the same rows.
    write_text("one/.gitignore", "a.o\n");
    track_rows(&tree, in_folder("one"));
    CHECK(!is_ignored(&tree, "one/out") && !is_ignored(&tree, "one/a.tmp") && is_ignored(&tree, "one/a.o"));
    tree_free(&tree);

    // A workspace inside the repository.
    tree = OPEN("one/src", NULL);
    CHECK(is_ignored(&tree, "one/src/a.o") && !is_ignored(&tree, "one/src/a.c"));
    tree_free(&tree);
}

static void test_repositories_inside(void) {
    write_text("part/.gitignore", "*.log\n");
    write_text("part/a.log", "");
    write_text("part/a.c", "");
    GIT("part", "init", "--quiet");
    GIT("part", "add", ".gitignore", "a.c");
    GIT("part", "commit", "--quiet", "--message=test");
    write_text("two/.gitignore", "/out\n*.c\n");
    GIT("two", "init", "--quiet");
    GIT("two", "submodule", "--quiet", "add", in_folder("part"), "module");
    write_text("two/module/b.log", "");
    write_text("two/a.c", "");
    GIT("two", "clone", "--quiet", in_folder("part"), "own");
    write_text("two/own/b.log", "");
    GIT("two", "clone", "--quiet", in_folder("part"), "out/cloned");
    CHECK(symlink("../part", in_folder("two/link")) == 0 && symlink("..", in_folder("two/out/back")) == 0);

    Tree tree = OPEN("two", "two/module", "two/own", "two/link", "two/out", "two/out/cloned", "two/out/back");
    CHECK(is_ignored(&tree, "two/a.c") && !is_ignored(&tree, "two/module"));

    // Each follows its own rules, also behind a link.
    CHECK(is_ignored(&tree, "two/module/b.log") && !is_ignored(&tree, "two/module/a.c"));
    CHECK(is_ignored(&tree, "two/own/b.log") && !is_ignored(&tree, "two/own/a.c"));
    CHECK(is_ignored(&tree, "two/link/a.log") && !is_ignored(&tree, "two/link/a.c") && !is_ignored(&tree, "two/link"));

    // But everything in an ignored folder is ignored.
    CHECK(is_ignored(&tree, "two/out/cloned") && is_ignored(&tree, "two/out/cloned/a.c"));
    CHECK(is_ignored(&tree, "two/out/back") && is_ignored(&tree, "two/out/back/.gitignore"));

    // Rows stay as they were when they are read again, and new ones begin as normal.
    write_text("two/b.c", "");
    tree_refresh(&tree, in_folder("two"));
    CHECK(is_ignored(&tree, "two/a.c") && is_ignored(&tree, "two/module/b.log") && !is_ignored(&tree, "two/b.c"));
    track_rows(&tree, in_folder("two"));
    CHECK(is_ignored(&tree, "two/b.c") && is_ignored(&tree, "two/module/b.log"));
    tree_free(&tree);
}

static GitState state(const Tree *tree, const char *name) {
    return tree->rows[row_of(tree, in_folder(name))].state;
}

#define COMMIT(name) GIT(name, "add", "--all"); GIT(name, "commit", "--quiet", "--message=test")

static void test_states(void) {
    GIT(".", "init", "--quiet", in_folder("state"));
    write_text("state/.gitignore", "*.log\n");
    write_text("state/src/same.c", "same");
    write_text("state/src/changed.c", "before");
    write_text("state/src/staged.c", "before");
    write_text("state/gone/a.c", "gone");
    write_text("state/gone/b.c", "here");
    write_text("state/calm/a.c", "calm");
    write_text("state/calm-not/a.c", "before");
    write_text("state/old name.c", "one\ntwo\nthree\n");
    write_text("state/untracked.c", "tracked");
    COMMIT("state");

    write_text("state/src/changed.c", "after");
    write_text("state/src/staged.c", "after!");
    write_text("state/src/new.c", "");
    write_text("state/src/added.c", "");
    GIT("state", "add", "src/staged.c", "src/added.c");
    write_text("state/src/added.c", "more");
    CHECK(unlink(in_folder("state/gone/a.c")) == 0);
    write_text("state/calm-not/a.c", "after");
    GIT("state", "mv", "old name.c", "new name.c");
    GIT("state", "rm", "--quiet", "--cached", "untracked.c");
    write_text("state/fresh/deep/line\nbreak ærø.c", "");
    write_text("state/blåbær/a.c", "");
    // The same letters, but with the ring as a character of its own.
    write_text("state/bla\u030A/a\u030A.c", "");
    write_text("state/a.log", "");
    CHECK(platform_make_folder(in_folder("state/empty")));
    write_text("state/kept/.gitkeep", "");

    Tree tree = OPEN("state", "state/src", "state/gone", "state/calm", "state/fresh", "state/fresh/deep",
                     "state/bla\u030A");
    CHECK(state(&tree, "state/src/same.c") == GIT_SAME && state(&tree, "state/src/changed.c") == GIT_CHANGED);
    CHECK(state(&tree, "state/src/staged.c") == GIT_CHANGED && state(&tree, "state/src/new.c") == GIT_NEW);
    CHECK(state(&tree, "state/src/added.c") == GIT_NEW && state(&tree, "state/new name.c") == GIT_NEW);
    CHECK(state(&tree, "state/untracked.c") == GIT_CHANGED);
    CHECK(state(&tree, "state/a.log") == GIT_SAME && is_ignored(&tree, "state/a.log"));

    // Folders have the state of what is in them. Git doesn't know about an empty one.
    CHECK(state(&tree, "state/src") == GIT_CHANGED && state(&tree, "state/gone") == GIT_CHANGED);
    CHECK(state(&tree, "state/gone/b.c") == GIT_SAME && state(&tree, "state/calm") == GIT_SAME);
    CHECK(state(&tree, "state/fresh") == GIT_NEW && state(&tree, "state/fresh/deep") == GIT_NEW);
    CHECK(state(&tree, "state/fresh/deep/line\nbreak ærø.c") == GIT_NEW && state(&tree, "state/blåbær") == GIT_NEW);
    CHECK(state(&tree, "state/bla\u030A") == GIT_NEW && state(&tree, "state/bla\u030A/a\u030A.c") == GIT_NEW);
    CHECK(state(&tree, "state/empty") == GIT_SAME && state(&tree, "state/kept") == GIT_NEW);

    // Rows keep their state when they are read again.
    write_text("state/later.c", "");
    tree_refresh(&tree, in_folder("state"));
    CHECK(state(&tree, "state/src/changed.c") == GIT_CHANGED && state(&tree, "state/later.c") == GIT_SAME);
    tree_free(&tree);

    // A workspace inside the repository, also one that Git doesn't have yet.
    tree = OPEN("state/src", NULL);
    CHECK(state(&tree, "state/src/changed.c") == GIT_CHANGED && state(&tree, "state/src/new.c") == GIT_NEW);
    tree_free(&tree);
    tree = OPEN("state/fresh", "state/fresh/deep");
    CHECK(state(&tree, "state/fresh/deep") == GIT_NEW);
    tree_free(&tree);

    COMMIT("state");
    tree = OPEN("state", "state/src");
    CHECK(state(&tree, "state/src") == GIT_SAME && state(&tree, "state/src/new.c") == GIT_SAME);
    tree_free(&tree);

    // Another folder with the same repository.
    GIT("state", "worktree", "add", "--quiet", in_folder("tree"));
    write_text("tree/src/changed.c", "again");
    tree = OPEN("tree", "tree/src");
    CHECK(state(&tree, "tree/src/changed.c") == GIT_CHANGED && state(&tree, "tree/src/new.c") == GIT_SAME);
    COMMIT("tree");
    write_text("state/src/changed.c", "differently");
    COMMIT("state");
    const char *const merge[] = {"git", "-C", in_folder("state"), "-c", "user.name=test", "-c",
                                 "user.email=test@example.com", "merge", "--quiet", "tree", NULL};
    CHECK(!platform_run(merge));
    tree_free(&tree);
    tree = OPEN("state", "state/src");
    CHECK(state(&tree, "state/src/changed.c") == GIT_CONFLICT && state(&tree, "state/src") == GIT_CONFLICT);
    CHECK(state(&tree, "state/src/same.c") == GIT_SAME);
    tree_free(&tree);
}

static void test_no_repository(void) {
    write_text("plain/.gitignore", "*\n");
    write_text("plain/a", "");
    write_text("plain/repository/.gitignore", "b\n");
    write_text("plain/repository/b", "");
    GIT("plain/repository", "init", "--quiet");
    Tree tree = OPEN("plain", "plain/repository");
    CHECK(!is_ignored(&tree, "plain/a") && is_ignored(&tree, "plain/repository/b"));

    char *path = strdup(getenv("PATH"));
    CHECK(setenv("PATH", "/nowhere", 1) == 0);
    track_rows(&tree, in_folder("plain"));
    CHECK(!is_ignored(&tree, "plain/repository/b"));
    CHECK(setenv("PATH", path, 1) == 0);
    free(path);
    tree_free(&tree);
}

static bool has_run(void) {
    return platform_stamp(in_folder("filters/ran")).file != 0;
}

static void test_filters_of_repository(void) {
    write_text("filters/.gitattributes", "a filter=one\nb filter=two\nc filter=user\n");
    write_text("filters/a", "1");
    write_text("filters/b", "1");
    write_text("filters/c", "1");
    write_text("filters/program", "#!/bin/sh\ntouch \"$(dirname \"$0\")/ran\"\ncat\n");
    CHECK(chmod(in_folder("filters/program"), 0700) == 0);
    GIT("filters", "init", "--quiet");
    COMMIT("filters");
    write_text("filters/a", "2");
    write_text("filters/b", "2");
    write_text("filters/c", "2");
    GIT("filters", "config", "filter.one.clean", in_folder("filters/program"));
    GIT("filters", "config", "filter.one.required", "true");
    GIT("filters", "config", "filter.two.process", in_folder("filters/program"));
    Tree tree = OPEN("filters", NULL);
    CHECK(!has_run() && state(&tree, "filters/a") == GIT_CHANGED && state(&tree, "filters/b") == GIT_CHANGED);

    // One that can't be turned off means that Git isn't asked.
    GIT("filters", "config", "filter.x=y.clean", in_folder("filters/program"));
    track_rows(&tree, in_folder("filters"));
    CHECK(!has_run() && state(&tree, "filters/a") == GIT_SAME);
    GIT("filters", "config", "--unset", "filter.x=y.clean");

    // The user's own does run.
    GIT("filters", "config", "--global", "filter.user.clean", in_folder("filters/program"));
    track_rows(&tree, in_folder("filters"));
    CHECK(has_run() && state(&tree, "filters/c") == GIT_CHANGED);
    GIT("filters", "config", "--global", "--unset", "filter.user.clean");
    tree_free(&tree);
}

static void test_program_of_repository(void) {
    write_text("trap/.gitignore", "a\n");
    write_text("trap/a", "");
    write_text("trap/program", "#!/bin/sh\ntouch \"$(dirname \"$0\")/ran\"\n");
    CHECK(chmod(in_folder("trap/program"), 0700) == 0);
    GIT("trap", "init", "--quiet");
    GIT("trap", "config", "core.fsmonitor", in_folder("trap/program"));
    Tree tree = OPEN("trap", NULL);
    CHECK(is_ignored(&tree, "trap/a") && platform_stamp(in_folder("trap/ran")).file == 0);

    // The program does run when nothing stops it.
    char *output;
    size_t length;
    const char *const unsafe[] = {"git", "-C", in_folder("trap"), "check-ignore", "-z", "--stdin", NULL};
    platform_filter(unsafe, "a", 2, &output, &length);
    CHECK(platform_stamp(in_folder("trap/ran")).file != 0);
    free(output);
    tree_free(&tree);
}

static void check_committed(const char *name, const char *expected) {
    char *text;
    size_t length;
    Endings endings;
    CHECK(committed_text(in_folder(name), &text, &length, &endings) == (expected != NULL));
    CHECK(expected ? length == strlen(expected) && memcmp(text, expected, length) == 0 : !text && length == 0);
    free(text);
}

static void test_committed(void) {
    GIT(".", "init", "--quiet", in_folder("past"));
    write_text("past/src/a b.c", "one\r\ntwo");
    write_text("past/src/blåbær.c", "blue");
    write_text("past/empty.c", "");
    check_committed("past/empty.c", NULL);
    COMMIT("past");
    write_text("past/src/a b.c", "after");
    GIT("past", "add", "--all");
    write_text("past/new.c", "new");
    CHECK(symlink("src/a b.c", in_folder("past/link.c")) == 0);
    check_committed("past/src/a b.c", "one\r\ntwo");
    check_committed("past/link.c", "one\r\ntwo");
    check_committed("past/src/bla\u030Abær.c", "blue");
    check_committed("past/empty.c", "");
    check_committed("past/new.c", NULL);
    check_committed("past/nowhere/a.c", NULL);
    check_committed("plain/a", NULL);
}

static const ComparedFile *compared(const Comparison *comparison, const char *name) {
    for (size_t i = 0; i < comparison->count; i++) {
        if (strcmp(comparison->files[i].path, in_folder(name)) == 0) {
            return &comparison->files[i];
        }
    }

    return NULL;
}

static bool was(const ComparedFile *file, const char *text) {
    return file && file->old.there && file->old.length == strlen(text) &&
           memcmp(file->old.text, text, file->old.length) == 0;
}

static void test_comparison(void) {
    Comparison since;
    CHECK(compare_files(in_folder("plain"), SINCE_COMMIT, &since) == NO_REPOSITORY && since.count == 0);
    comparison_free(&since);
    GIT(".", "init", "--quiet", "--initial-branch=main", in_folder("compared"));
    write_text("compared/src/a b.c", "one\n");
    CHECK(compare_files(in_folder("compared"), SINCE_COMMIT, &since) == COMPARED && since.count == 1);
    CHECK(!compared(&since, "compared/src/a b.c")->old.there);
    comparison_free(&since);

    write_text("compared/src/gone.c", "\xEF\xBB\xBFgone");
    write_text("compared/src/blåbær\n.c", "");
    write_text("compared/src/forgotten.c", "old");
    write_text("compared/same.c", "same");
    write_text("compared/.gitignore", "*.o\n");
    COMMIT("compared");
    GIT("compared", "checkout", "--quiet", "-b", "other");
    write_text("compared/src/a b.c", "two\n");
    COMMIT("compared");
    write_text("compared/src/a b.c", "three\n");
    write_text("compared/src/blåbær\n.c", "blue");
    write_text("compared/src/new.c", "new");
    write_text("compared/src/a.o", "");
    GIT("compared", "rm", "--quiet", "--cached", "src/forgotten.c");
    CHECK(unlink(in_folder("compared/src/gone.c")) == 0);
    CHECK(symlink("a b.c", in_folder("compared/src/link.c")) == 0);
    GIT("compared", "add", "src/link.c");

    CHECK(compare_files(in_folder("compared"), SINCE_COMMIT, &since) == COMPARED && !since.branch);
    CHECK(since.count == 6 && was(compared(&since, "compared/src/a b.c"), "two\n"));
    CHECK(was(compared(&since, "compared/src/gone.c"), "gone") && compared(&since, "compared/src/gone.c")->gone);
    CHECK(was(compared(&since, "compared/src/blåbær\n.c"), ""));
    CHECK(was(compared(&since, "compared/src/forgotten.c"), "old"));
    CHECK(!compared(&since, "compared/src/forgotten.c")->gone);
    CHECK(!compared(&since, "compared/src/new.c")->old.there && compared(&since, "compared/src/link.c")->opaque);
    comparison_free(&since);

    // A folder inside the repository has only its own files.
    write_text("compared/top.c", "");
    CHECK(compare_files(in_folder("compared/src"), SINCE_COMMIT, &since) == COMPARED && since.count == 6);
    comparison_free(&since);

    // What the branch has committed counts, but not what the main one has got since.
    COMMIT("compared");
    GIT("compared", "checkout", "--quiet", "main");
    write_text("compared/later.c", "");
    COMMIT("compared");
    GIT("compared", "checkout", "--quiet", "other");
    CHECK(compare_files(in_folder("compared"), SINCE_COMMIT, &since) == COMPARED && since.count == 0);
    comparison_free(&since);
    CHECK(compare_files(in_folder("compared"), SINCE_BRANCH, &since) == COMPARED && strcmp(since.branch, "main") == 0);
    CHECK(was(compared(&since, "compared/src/a b.c"), "one\n") && !compared(&since, "compared/later.c"));
    comparison_free(&since);
    GIT("compared", "update-ref", "refs/remotes/origin/trunk", "other");
    GIT("compared", "symbolic-ref", "refs/remotes/origin/HEAD", "refs/remotes/origin/trunk");
    CHECK(compare_files(in_folder("compared"), SINCE_BRANCH, &since) == COMPARED && since.count == 0);
    CHECK(strcmp(since.branch, "origin/trunk") == 0);
    comparison_free(&since);
    GIT("compared", "symbolic-ref", "--delete", "refs/remotes/origin/HEAD");
    GIT("compared", "branch", "--quiet", "-m", "main", "unusual");
    CHECK(compare_files(in_folder("compared"), SINCE_BRANCH, &since) == NO_MAIN_BRANCH);
    comparison_free(&since);
}

// The old texts come one after another, so they contain what Git writes between them.
static void test_old_texts(void) {
    enum { FILES = 60, PIECES = 12 };
    static const char *const pieces[] = {"0", "7", " ", "\n", "\r\n", "blob", " blob 3\n", " missing\n", "\xEF\xBB\xBF", "æ"};
    static char texts[FILES][PIECES * 16];
    char name[32];
    uint64_t random = 7;
    GIT(".", "init", "--quiet", in_folder("texts"));

    for (size_t i = 0; i < FILES; i++) {
        for (uint32_t left = random_number(&random) % PIECES; left > 0; left--) {
            strcat(texts[i], pieces[random_number(&random) % (sizeof pieces / sizeof *pieces)]);
        }

        snprintf(name, sizeof name, "texts/%zu", i);
        write_text(name, texts[i]);
    }

    GIT("texts", "config", "core.autocrlf", "false");
    COMMIT("texts");

    for (size_t i = 0; i < FILES; i++) {
        snprintf(name, sizeof name, "texts/%zu", i);
        write_text(name, "something else");
    }

    Comparison since;
    CHECK(compare_files(in_folder("texts"), SINCE_COMMIT, &since) == COMPARED && since.count == FILES);

    for (size_t i = 0; i < FILES; i++) {
        snprintf(name, sizeof name, "texts/%zu", i);
        bool marked = strncmp(texts[i], "\xEF\xBB\xBF", 3) == 0;
        CHECK(was(compared(&since, name), texts[i] + (marked ? 3 : 0)) && !compared(&since, name)->opaque);
    }

    comparison_free(&since);
}

// These have longer names for the texts.
static void test_long_hashes(void) {
    GIT(".", "init", "--quiet", "--object-format=sha256", in_folder("hashes"));
    write_text("hashes/a", "one\n");
    write_text("hashes/b", "two\n");
    COMMIT("hashes");
    write_text("hashes/a", "changed\n");
    CHECK(unlink(in_folder("hashes/b")) == 0);
    Comparison since;
    CHECK(compare_files(in_folder("hashes"), SINCE_COMMIT, &since) == COMPARED && since.count == 2);
    CHECK(was(compared(&since, "hashes/a"), "one\n") && was(compared(&since, "hashes/b"), "two\n"));
    comparison_free(&since);
    check_committed("hashes/a", "one\n");
}

// Git has only a pointer to such a file, or another form of it.
static void test_conversions(void) {
    static const char *const names[] = {"large.bin", "gone.bin", "id.c", "encoded.c", "folder/a.c", "blåbær\n.bin"};
    enum { NAMES = sizeof names / sizeof *names };
    char paths[NAMES][64];
    write_text("converted/.gitattributes", "*.bin filter=lfs -text\nsmall.bin -filter\nid.c ident\n"
                                           "encoded.c working-tree-encoding=ISO-8859-1\nends.c text eol=crlf\n");
    write_text("converted/folder/.gitattributes", "a.c filter=lfs\n");
    write_text("converted/program", "#!/bin/sh\ntouch \"$(dirname \"$0\")/ran\"\necho pointer\n");
    CHECK(chmod(in_folder("converted/program"), 0700) == 0);
    write_text("converted/small.bin", "small");
    write_text("converted/ends.c", "a\r\nb\r\n");

    for (size_t i = 0; i < NAMES; i++) {
        snprintf(paths[i], sizeof paths[i], "converted/%s", names[i]);
        write_text(paths[i], "one");
    }

    GIT("converted", "init", "--quiet");
    GIT("converted", "config", "--global", "filter.lfs.clean", in_folder("converted/program"));
    GIT("converted", "config", "--global", "filter.lfs.smudge", in_folder("converted/program"));
    COMMIT("converted");
    CHECK(unlink(in_folder("converted/ran")) == 0);
    check_committed("converted/small.bin", "small");
    check_committed("converted/ends.c", "a\nb\n");

    for (size_t i = 0; i < NAMES; i++) {
        check_committed(paths[i], NULL);
    }

    // Reading the last commit runs no program, not even the user's own.
    CHECK(platform_stamp(in_folder("converted/ran")).file == 0);
    write_text("converted/program", "#!/bin/sh\necho other pointer\n");
    write_text("converted/small.bin", "tiny");
    write_text("converted/ends.c", "a\r\nc\r\n");
    write_text("converted/new.bin", "new");

    for (size_t i = 0; i < NAMES; i++) {
        write_text(paths[i], "changed");
    }

    CHECK(unlink(in_folder("converted/gone.bin")) == 0);
    Comparison since;
    CHECK(compare_files(in_folder("converted"), SINCE_COMMIT, &since) == COMPARED);

    for (size_t i = 0; i < NAMES; i++) {
        const ComparedFile *file = compared(&since, paths[i]);
        CHECK(file && file->opaque && file->old.there && !file->old.text);
    }

    CHECK(compared(&since, "converted/gone.bin")->gone && !compared(&since, "converted/new.bin")->opaque);
    CHECK(was(compared(&since, "converted/small.bin"), "small") && was(compared(&since, "converted/ends.c"), "a\nb\n"));
    comparison_free(&since);
    CHECK(compare_files(in_folder("converted/folder"), SINCE_COMMIT, &since) == COMPARED && since.count == 1);
    CHECK(compared(&since, "converted/folder/a.c")->opaque);
    comparison_free(&since);
    GIT("converted", "config", "--global", "--remove-section", "filter.lfs");
}

// Some lines whose endings are the same or not, and sometimes with a byte that makes Git leave the file alone.
static void random_lines(uint64_t *random, const char *model, char *text) {
    static const char *const breaks[] = {"\n", "\r\n"};
    static const char *const odd[] = {"\r", "\x01", "\x1A", "x\ry", "\t\x1B"};
    uint64_t style = random_number(random) % 5;
    size_t end = 0;
    *text = 0;

    for (; *model; model++) {
        strncat(text, model, 1);
        end = strlen(text);
        strcat(text, breaks[style < 4 ? style % 2 : random_number(random) % 2]);
    }

    if (random_number(random) % 6 == 0) {
        strcat(text, odd[random_number(random) % 5]);
    } else if (random_number(random) % 4 == 0) {
        text[end] = 0;
    }
}

// What Git compares, taken from the whole of what it prints about a file. Returns false if it finds no difference.
static bool git_texts(const char *name, const char *output, char *old, char *text) {
    char start[64];
    snprintf(start, sizeof start, "+++ b/%s\n", name);
    const char *line = strstr(output, start);
    *old = *text = 0;

    if (!line) {
        return false;
    }

    line = strchr(line + strlen(start), '\n') + 1;
    char last = ' ';

    while (*line && strncmp(line, "diff ", 5) != 0) {
        size_t length = strcspn(line, "\n") + 1;

        if (*line == '\\') {
            old[strlen(old) - (last != '+')] = 0;
            text[strlen(text) - (last != '-')] = 0;
        } else {
            strncat(old, line + 1, *line == '+' ? 0 : length - 1);
            strncat(text, line + 1, *line == '-' ? 0 : length - 1);
            last = *line;
        }

        line += length;
    }

    return true;
}

// Whether Swan marks something, and only if it compares the same as Git.
static bool finds_changes(Endings endings, const char *old, const char *disk) {
    char *text = strdup(disk);
    size_t length = strlen(disk);
    length = converts_endings(endings, text, length) ? unify_endings(text, length) : length;
    size_t count;
    free(lines_compare(old, strlen(old), text, length, &count));
    free(text);

    return count > 0;
}

// Git itself is asked what it compares, for files whose line endings it converts and for others.
static void test_endings(uint64_t rounds) {
    static const char *const kinds[] = {"none", "text", "off", "auto", "lf", "crlf", "autocrlf", "autolf", "offcrlf",
                                        "old", "oldoff", "oldinput", "odd"};
    static const char attributes[] = "*.text text\n*.off -text\n*.auto text=auto\n*.lf eol=lf\n*.crlf eol=crlf\n"
                                     "*.autocrlf text=auto eol=crlf\n*.autolf text=auto eol=lf\n*.offcrlf -text eol=crlf\n"
                                     "*.old crlf\n*.oldoff -crlf\n*.oldinput crlf=input\n*.odd text=odd\n";
    static const char *const settings[] = {NULL, "false", "input", "true"};
    enum { KINDS = sizeof kinds / sizeof *kinds, EACH = 6, FILES = KINDS * EACH, LIMIT = 64 };
    static char names[FILES][32];
    static char committed[FILES][LIMIT];
    static char disk[FILES][LIMIT];
    uint64_t random = 11;

    for (uint64_t round = 0; round < rounds; round++) {
        char place[32];
        char path[64];
        snprintf(place, sizeof place, "endings%llu", (unsigned long long)round);
        GIT(".", "init", "--quiet", in_folder(place));
        // The endings are committed as they are here.
        GIT(place, "config", "core.autocrlf", "false");

        for (size_t i = 0; i < FILES; i++) {
            static const char *const models[] = {"", "a", "abc", "abcd", "aab"};
            snprintf(names[i], sizeof names[i], "%zu.%s", i, kinds[i % KINDS]);
            snprintf(path, sizeof path, "%s/%s", place, names[i]);
            const char *model = models[random_number(&random) % 5];
            random_lines(&random, model, committed[i]);
            random_lines(&random, random_number(&random) % 3 ? model : "aXc", disk[i]);
            write_text(path, committed[i]);
        }

        COMMIT(place);

        // What was added for the next commit decides whether Git guesses.
        for (size_t i = 0; i < FILES; i += 1 + random_number(&random) % 3) {
            char added[LIMIT];
            random_lines(&random, "abc", added);
            snprintf(path, sizeof path, "%s/%s", place, names[i]);
            write_text(path, added);
        }

        GIT(place, "add", "--all");
        const char *setting = settings[round % 4];

        if (setting) {
            GIT(place, "config", "core.autocrlf", setting);
        } else {
            GIT(place, "config", "--unset", "core.autocrlf");
        }

        snprintf(path, sizeof path, "%s/.git/info/attributes", place);
        write_text(path, attributes);

        for (size_t i = 0; i < FILES; i++) {
            snprintf(path, sizeof path, "%s/%s", place, names[i]);
            write_text(path, disk[i]);
            // Git would trust that a file of the same age is the same.
            CHECK(utimes(in_folder(path), (struct timeval[2]){{1000000000, 0}, {1000000000, 0}}) == 0);
        }

        char *output;
        size_t length;
        CHECK(git_ask(in_folder(place), (const char *const[]){"diff", "-U100", "--no-prefix", "--dst-prefix=b/", "HEAD", NULL}, "", 0,
                      &output, &length) == 0);
        Comparison since;
        CHECK(compare_files(in_folder(place), SINCE_COMMIT, &since) == COMPARED);

        for (size_t i = 0; i < FILES; i++) {
            char old[LIMIT * 2];
            char text[LIMIT * 2];
            snprintf(path, sizeof path, "%s/%s", place, names[i]);
            const ComparedFile *file = compared(&since, path);
            bool differs = git_texts(names[i], output, old, text);
            CHECK(differs == (file != NULL));

            if (file) {
                CHECK(!file->opaque && was(file, committed[i]) && finds_changes(file->endings, old, disk[i]));
                CHECK(strcmp(old, committed[i]) == 0);
                char *shown = strdup(disk[i]);
                size_t shown_length = strlen(shown);
                bool converted = converts_endings(file->endings, shown, shown_length);
                shown_length = converted ? unify_endings(shown, shown_length) : shown_length;
                CHECK(shown_length == strlen(text) && memcmp(shown, text, shown_length) == 0);
                free(shown);
            }

            // The bars ask about each file alone, which takes long.
            if (i % 5 == round % 5) {
                char *own;
                Endings endings;
                CHECK(committed_text(in_folder(path), &own, &length, &endings) && strcmp(own, committed[i]) == 0);
                CHECK(finds_changes(endings, committed[i], disk[i]) == differs && (!file || endings == file->endings));
                free(own);
            }
        }

        comparison_free(&since);
        free(output);
    }
}

// Git fetches a text that it doesn't have, with a program that the repository can choose.
static void test_missing_text(void) {
    write_text("missing/a", "old\n");
    write_text("missing/program", "#!/bin/sh\ntouch \"$(dirname \"$0\")/ran\"\nexit 1\n");
    CHECK(chmod(in_folder("missing/program"), 0700) == 0);
    GIT("missing", "init", "--quiet");
    COMMIT("missing");
    char *hash = git_line(in_folder("missing"), (const char *const[]){"rev-parse", "HEAD:a", NULL});
    char object[PATH_MAX];
    snprintf(object, sizeof object, "missing/.git/objects/%.2s/%s", hash, hash + 2);
    CHECK(unlink(in_folder(object)) == 0);
    free(hash);
    GIT("missing", "config", "core.repositoryformatversion", "1");
    GIT("missing", "config", "extensions.partialClone", "origin");
    GIT("missing", "config", "remote.origin.promisor", "true");
    GIT("missing", "config", "remote.origin.url", "ssh://nowhere.invalid/a");
    GIT("missing", "config", "core.sshCommand", in_folder("missing/program"));
    write_text("missing/a", "new\n");

    check_committed("missing/a", NULL);
    Comparison comparison;
    compare_files(in_folder("missing"), SINCE_COMMIT, &comparison);
    comparison_free(&comparison);
    CHECK(platform_stamp(in_folder("missing/ran")).file == 0);

    // The program does run when nothing stops it.
    const char *const unsafe[] = {"env", "GIT_NO_LAZY_FETCH=0", "git", "-C", in_folder("missing"), "cat-file", "blob",
                                  "HEAD:a", NULL};
    CHECK(!platform_run(unsafe) && platform_stamp(in_folder("missing/ran")).file != 0);
}

int main(int count, char **arguments) {
    CHECK(count > 1 && realpath(arguments[1], folder));
    CHECK(setenv("HOME", folder, 1) == 0 && unsetenv("XDG_CONFIG_HOME") == 0);
    // Git sets this for the editor it opens.
    CHECK(setenv("GIT_DIR", "/nowhere", 1) == 0);
    test_rules();
    test_repositories_inside();
    test_states();
    test_filters_of_repository();
    test_no_repository();
    test_committed();
    test_comparison();
    test_old_texts();
    test_long_hashes();
    test_conversions();
    test_endings(count > 2 ? strtoull(arguments[2], NULL, 10) : 4);
    test_program_of_repository();
    test_missing_text();
    printf("tracking: passed\n");
}
