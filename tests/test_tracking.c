#include "test.h"

#include "git/committed.h"
#include "git/comparison.h"
#include "git/folder.h"
#include "git/index.h"
#include "git/git.h"
#include "git/ignored.h"
#include "git/lines.h"
#include "sidebar/tracking.h"

#include <fcntl.h>
#include <fts.h>
#include <limits.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/xattr.h>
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
                           "-c", "commit.gpgsign=false", "-c", "protocol.file.allow=always",
                           // It would go on in the background, and move the objects that a test looks for.
                           "-c", "maintenance.auto=false"};

    for (int i = 13; *arguments; i++) {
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

static bool holds_ignored(const char *asked, const char *name) {
    char *root = platform_resolve(in_folder(asked));
    char *path = platform_resolve(in_folder(name));
    IgnoredPaths ignored = {0};
    CHECK(root && path);
    ignored_add(&ignored, root);
    bool holds = ignored_holds(&ignored, path);
    ignored_free(&ignored);
    free(root);
    free(path);

    return holds;
}

static void test_ignored_paths(void) {
    write_text("list/.gitignore", "/out\n*.gen.h\n");
    write_text("list/a.c", "");
    write_text("list/a\u030A.gen.h", "");
    write_text("list/line\nbreak.gen.h", "");
    write_text("list/kept.gen.h", "");
    write_text("list/out-not/a.c", "");
    write_text("list/out/deep/a.c", "");
    write_text("list/out/kept.c", "");
    write_text("list/src/.gitignore", "local.h\n");
    write_text("list/src/local.h", "");
    write_text("list/local.h", "");
    write_text("list/inner/.gitignore", "own.c\n");
    write_text("list/inner/own.c", "");
    write_text("list/python/.gitignore", "*\n");
    write_text("list/python/a.c", "");
    CHECK(!holds_ignored("list", "list/out/deep/a.c"));
    GIT("list", "init", "--quiet");
    GIT("list", "add", "--force", "kept.gen.h", "out/kept.c");
    GIT("list/inner", "init", "--quiet");

    CHECK(holds_ignored("list", "list/out/deep/a.c") && holds_ignored("list", "list/out/deep"));
    CHECK(holds_ignored("list", "list/a\u030A.gen.h") && holds_ignored("list", "list/line\nbreak.gen.h"));
    CHECK(!holds_ignored("list", "list/kept.gen.h") && !holds_ignored("list", "list/out/kept.c"));
    CHECK(!holds_ignored("list", "list/a.c") && !holds_ignored("list", "list/out-not/a.c"));
    CHECK(holds_ignored("list", "list/src/local.h") && !holds_ignored("list", "list/local.h"));
    CHECK(holds_ignored("list/src", "list/src/local.h") && !holds_ignored("list/src", "list/a\u030A.gen.h"));
    CHECK(!holds_ignored("list", "list/inner/own.c") && holds_ignored("list/inner", "list/inner/own.c"));

    CHECK(holds_ignored("list", "list/python/a.c") && !holds_ignored("list/python", "list/python/a.c"));

    // Someone who opens an ignored folder wants to see what is in it.
    CHECK(!holds_ignored("list/out", "list/out/deep/a.c") && !holds_ignored("list/out/deep", "list/out/deep/a.c"));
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
    CHECK(symlink("a b.c", in_folder("compared/src/new link.c")) == 0);
    CHECK(symlink("nowhere", in_folder("compared/src/new lost link.c")) == 0);

    CHECK(compare_files(in_folder("compared"), SINCE_COMMIT, &since) == COMPARED && !since.branch);
    CHECK(since.count == 8 && was(compared(&since, "compared/src/a b.c"), "two\n"));
    CHECK(was(compared(&since, "compared/src/gone.c"), "gone") && compared(&since, "compared/src/gone.c")->gone);
    CHECK(was(compared(&since, "compared/src/blåbær\n.c"), ""));
    CHECK(was(compared(&since, "compared/src/forgotten.c"), "old"));
    CHECK(!compared(&since, "compared/src/forgotten.c")->gone);
    CHECK(!compared(&since, "compared/src/new.c")->old.there && compared(&since, "compared/src/link.c")->opaque);
    CHECK(!compared(&since, "compared/src/new.c")->opaque && compared(&since, "compared/src/new link.c")->opaque);
    CHECK(compared(&since, "compared/src/new lost link.c")->opaque);
    comparison_free(&since);

    // A folder inside the repository has only its own files.
    write_text("compared/top.c", "");
    CHECK(compare_files(in_folder("compared/src"), SINCE_COMMIT, &since) == COMPARED && since.count == 8);
    comparison_free(&since);

    // What the branch has committed counts, but not what the main one has got since.
    COMMIT("compared");
    GIT("compared", "checkout", "--quiet", "main");
    write_text("compared/later.c", "");
    COMMIT("compared");
    GIT("compared", "checkout", "--quiet", "other");
    CHECK(compare_files(in_folder("compared"), SINCE_COMMIT, &since) == COMPARED && since.count == 0);
    comparison_free(&since);
    CHECK(compare_files(in_folder("compared"), SINCE_BRANCH, &since) == COMPARED);
    CHECK(strcmp(since.branch, "main") == 0);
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

// The index has a text that is too large to read, so that only the old one says how it ends.
static void test_large_index(void) {
    enum { LINES = 6 << 20 };
    char *large = malloc(LINES * 3 + 1);
    CHECK(large);

    for (size_t i = 0; i < LINES; i++) {
        memcpy(large + i * 3, "a\r\n", 4);
    }

    GIT(".", "init", "--quiet", in_folder("large"));
    write_text("large/a.c", "a\r\nb\r\n");
    COMMIT("large");
    write_text("large/a.c", large);
    GIT("large", "add", "a.c");
    GIT("large", "config", "core.autocrlf", "true");
    write_text("large/a.c", "a\r\nc\r\n");
    Comparison since;
    CHECK(compare_files(in_folder("large"), SINCE_COMMIT, &since) == COMPARED);
    const ComparedFile *file = compared(&since, "large/a.c");
    CHECK(was(file, "a\r\nb\r\n") && file->endings == ENDINGS_KEPT);
    comparison_free(&since);
    free(large);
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
    CHECK(compare_files(in_folder("converted/folder"), SINCE_COMMIT, &since) == COMPARED);
    CHECK(since.count == 1);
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

static void lose_object(const char *name, const char *object) {
    char *hash = git_line(in_folder(name), (const char *const[]){"rev-parse", object, NULL});
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/.git/objects/%.2s/%s", name, hash, hash + 2);
    CHECK(unlink(in_folder(path)) == 0);
    free(hash);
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
    // The texts of the main branch, the current one and one that is being merged into it.
    enum { MAIN, OURS, THEIRS, SIDES };
    static const char *const branches[] = {"main", "ours", "theirs"};
    static char committed[SIDES][FILES][LIMIT];
    static bool there[SIDES][FILES];
    static char disk[FILES][LIMIT];
    uint64_t random = 11;

    for (uint64_t round = 0; round < rounds; round++) {
        char place[32];
        char path[64];
        snprintf(place, sizeof place, "endings%llu", (unsigned long long)round);
        GIT(".", "init", "--quiet", "--initial-branch=main", in_folder(place));
        // The endings are committed as they are here.
        GIT(place, "config", "core.autocrlf", "false");

        for (size_t i = 0; i < FILES; i++) {
            static const char *const models[] = {"", "a", "abc", "abcd", "aab"};
            snprintf(names[i], sizeof names[i], "%zu.%s", i, kinds[i % KINDS]);
            snprintf(path, sizeof path, "%s/%s", place, names[i]);
            const char *model = models[random_number(&random) % 5];
            random_lines(&random, random_number(&random) % 3 ? model : "aXc", disk[i]);
            // Only one of the two branches can delete it.
            uint64_t deletes = random_number(&random) % 8;

            for (int side = MAIN; side < SIDES; side++) {
                there[side][i] = side == MAIN || deletes != (uint64_t)side;
                random_lines(&random, random_number(&random) % 3 ? model : "aYc", committed[side][i]);
            }
        }

        for (int side = MAIN; side < SIDES; side++) {
            if (side != MAIN) {
                GIT(place, "checkout", "--quiet", "-b", branches[side], "main");
            }

            for (size_t i = 0; i < FILES; i++) {
                snprintf(path, sizeof path, "%s/%s", place, names[i]);

                if (there[side][i]) {
                    write_text(path, committed[side][i]);
                } else {
                    CHECK(unlink(in_folder(path)) == 0);
                }
            }

            snprintf(path, sizeof path, "%s/lost.c", place);
            write_text(path, branches[side]);
            COMMIT(place);
        }

        // It fails, as there are conflicts.
        GIT(place, "checkout", "--quiet", "ours");
        const char *const merge[] = {"git", "-C", in_folder(place), "-c", "user.name=test", "-c",
                                     "user.email=test@example.com", "merge", "--quiet", "--no-commit", "theirs", NULL};
        CHECK(!platform_run(merge));

        // What was added for the next commit decides whether Git guesses.
        for (size_t i = 0; i < FILES; i += 1 + random_number(&random) % 5) {
            char added[LIMIT];
            random_lines(&random, "abc", added);
            snprintf(path, sizeof path, "%s/%s", place, names[i]);
            unlink(in_folder(path));

            if (random_number(&random) % 4) {
                write_text(path, added);
            } else {
                CHECK(symlink("target", in_folder(path)) == 0);
            }

            GIT(place, "add", names[i]);
            CHECK(unlink(in_folder(path)) == 0);
        }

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

        char *outputs[] = {[MAIN] = NULL, [OURS] = NULL};
        bool lost = round % 2;
        size_t length;

        for (int side = MAIN; side <= OURS; side++) {
            const char *const question[] = {"diff", "-U100", "--no-renames", "--no-prefix", "--dst-prefix=b/",
                                            branches[side], NULL};
            CHECK(git_ask(in_folder(place), question, "", 0, &outputs[side], &length) == 0);
        }

        // Git can't compare any more then, and Swan has to ask in another way.
        if (lost) {
            lose_object(place, "main:lost.c");
            lose_object(place, "ours:lost.c");
        }

        for (int side = OURS; side >= MAIN; side--) {
            const char *output = outputs[side];
            Comparison since;
            CHECK(compare_files(in_folder(place), side == MAIN ? SINCE_BRANCH : SINCE_COMMIT, &since) == COMPARED);
            // The bars only compare with the last commit.
            GIT(place, "symbolic-ref", "HEAD", side == MAIN ? "refs/heads/main" : "refs/heads/ours");
            snprintf(path, sizeof path, "%s/lost.c", place);
            const ComparedFile *conflict = compared(&since, path);
            CHECK(conflict && conflict->opaque == lost && (lost || was(conflict, branches[side])));

            for (size_t i = 0; i < FILES; i++) {
                char old[LIMIT * 2];
                char text[LIMIT * 2];
                snprintf(path, sizeof path, "%s/%s", place, names[i]);
                const char *before = committed[side][i];
                const ComparedFile *file = compared(&since, path);
                Endings endings = ENDINGS_KEPT;
                // The bars ask about each file alone, which takes long.
                bool asks = there[side][i] && i % 5 == round % 5;

                if (asks) {
                    char *own;
                    CHECK(committed_text(in_folder(path), &own, &length, &endings) && strcmp(own, before) == 0);
                    CHECK(!file || endings == file->endings);
                    free(own);
                }

                snprintf(old, sizeof old, "diff --git %s b/%s\ndeleted file", names[i], names[i]);

                // Without the file in the commit or the index, Git has nothing to compare.
                if (!there[side][i] || strstr(output, old)) {
                    continue;
                }

                bool differs = git_texts(names[i], output, old, text);

                // Without all texts, Swan also lists a file that was changed back.
                CHECK(differs == (file != NULL) || (lost && file && !finds_changes(file->endings, before, disk[i])));
                CHECK(!asks || finds_changes(endings, before, disk[i]) == differs);

                if (differs) {
                    CHECK(!file->opaque && was(file, before) && finds_changes(file->endings, old, disk[i]));
                    CHECK(strcmp(old, before) == 0);
                    char *shown = strdup(disk[i]);
                    size_t shown_length = strlen(shown);
                    bool converted = converts_endings(file->endings, shown, shown_length);
                    shown_length = converted ? unify_endings(shown, shown_length) : shown_length;
                    CHECK(shown_length == strlen(text) && memcmp(shown, text, shown_length) == 0);
                    free(shown);
                }
            }

            comparison_free(&since);
            free(outputs[side]);
        }
    }
}

static void check_large(const char *name, const char *old, const char *added, Endings expected) {
    enum { LARGE = COMPARED_LIMIT + 1 };
    char path[64];
    char inner[64];
    snprintf(inner, sizeof inner, "%s/e\xCC\x81", name);
    snprintf(path, sizeof path, "%s/a [b]*.c", inner);
    GIT(".", "init", "--quiet", in_folder(name));
    GIT(name, "config", "core.autocrlf", "false");
    write_text(path, old);
    COMMIT(name);
    char *large = malloc(LARGE + 16);
    size_t length = 0;

    while (length < LARGE) {
        length += strlen(strcpy(large + length, added));
    }

    write_text(path, large);
    free(large);
    GIT(name, "add", "--all");
    write_text(path, "one\r\nthree\r\n");
    GIT(name, "config", "core.autocrlf", "true");
    Comparison since;
    CHECK(compare_files(in_folder(inner), SINCE_COMMIT, &since) == COMPARED);
    const ComparedFile *file = compared(&since, path);
    CHECK(was(file, old) && file->endings == expected);
    comparison_free(&since);
}

// Swan doesn't read these, but how they end decides what Git does with the file.
static void test_large_texts_in_index(void) {
    check_large("large pairs", "one\ntwo\n", "one\r\n", ENDINGS_KEPT);
    check_large("large mixed", "one\ntwo\n", "one\r\ntwo\n", ENDINGS_KEPT);
    check_large("large lines", "one\r\ntwo\r\n", "one\n", ENDINGS_GUESSED);
}

static void test_lost_text_in_index(void) {
    GIT(".", "init", "--quiet", in_folder("lost pairs"));
    GIT("lost pairs", "config", "core.autocrlf", "false");
    write_text("lost pairs/a.c", "one\r\ntwo\r\n");
    COMMIT("lost pairs");
    write_text("lost pairs/a.c", "one\r\ntwo\r\nthree\r\n");
    GIT("lost pairs", "add", "a.c");
    lose_object("lost pairs", ":a.c");
    write_text("lost pairs/a.c", "one\r\nnew\r\n");
    GIT("lost pairs", "config", "core.autocrlf", "true");
    Comparison since;
    CHECK(compare_files(in_folder("lost pairs"), SINCE_COMMIT, &since) == COMPARED && since.count == 1);
    CHECK(was(&since.files[0], "one\r\ntwo\r\n") && since.files[0].endings == ENDINGS_KEPT);
    comparison_free(&since);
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

// Everything that Git keeps in a folder. Even a lock that is gone again leaves the folder with another time.
static void read_kept(const char *name, char *kept, size_t size) {
    char *const roots[] = {(char *)in_folder(name), NULL};
    FTS *files = fts_open(roots, FTS_PHYSICAL | FTS_NOCHDIR, NULL);
    CHECK(files);
    size_t length = 0;

    for (FTSENT *file; (file = fts_read(files));) {
        // Git gives an object that it needs again a new time, and the shared part of a split index when it reads it.
        const struct timespec none = {0};
        bool renewed = file->fts_info == FTS_F &&
                       (strstr(file->fts_path, "/objects/") || strstr(file->fts_path, "/sharedindex."));
        const struct stat *status = file->fts_statp;
        struct timespec modified = renewed ? none : status->st_mtimespec;
        length += (size_t)snprintf(kept + length, size - length, "%s %llu %lld %ld.%09ld\n", file->fts_path,
                                   status->st_ino, status->st_size, modified.tv_sec, modified.tv_nsec);
        CHECK(length < size);
    }

    CHECK(fts_close(files) == 0);
}

static void write_at(time_t seconds, const char *name, const char *file, const char *text) {
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/%s", name, file);
    write_text(path, text);
    CHECK(utimensat(AT_FDCWD, in_folder(path), (const struct timespec[]){{seconds, 0}, {seconds, 0}}, 0) == 0);
}

enum { EARLIER = 1000000000, LATER = 1100000000, LATEST = 1200000000 };

static void make_repository(const char *name) {
    static const char *const files[] = {"changed.c", "folder/changed.c", "gone.c", "staged.c"};
    GIT(".", "init", "--quiet", "--initial-branch=main", in_folder(name));

    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        write_at(EARLIER, name, files[i], "old");
    }

    write_at(EARLIER, name, "same.c", "same");
    write_at(EARLIER, name, "folder/same.c", "same");
    write_at(EARLIER, name, "left out/a.c", "old");
}

// Git has another time for the files that are the same, and would like to write down the new one.
static void save_same(time_t seconds, const char *name) {
    write_at(seconds, name, "same.c", "same");
    write_at(seconds, name, "folder/same.c", "same");
}

#define CHANGES "*changed.c *folder/changed.c -gone.c +new.c *staged.c"

static void make_changes(const char *name) {
    char gone[PATH_MAX];
    snprintf(gone, sizeof gone, "%s/gone.c", name);
    CHECK(unlink(in_folder(gone)) == 0);
    write_at(LATER, name, "staged.c", "new");
    GIT(name, "add", "staged.c");
    write_at(LATER, name, "changed.c", "new");
    write_at(LATER, name, "folder/changed.c", "new");
    write_at(LATER, name, "new.c", "new");
    save_same(LATER, name);
}

// Each has a sign for what happened to it, and a question mark if only its name is of use.
static void check_changes(const char *name, Since since, const char *expected) {
    Comparison comparison;
    char found[1024] = "";
    CHECK(compare_files(in_folder(name), since, &comparison) == COMPARED);

    for (size_t i = 0; i < comparison.count; i++) {
        const ComparedFile *file = &comparison.files[i];
        size_t length = strlen(found);
        snprintf(found + length, sizeof found - length, "%s%c%s%s", i > 0 ? " " : "",
                 file->gone ? '-' : file->old.there ? '*' : '+', file->path + strlen(in_folder(name)) + 1,
                 file->opaque ? "?" : "");
    }

    comparison_free(&comparison);

    if (strcmp(found, expected) != 0) {
        fprintf(stderr, "%s: found %s instead of %s\n", name, found, expected);
        CHECK(!"the same");
    }
}

// Asks everything that Swan can want to know, twice.
static void check_quiet(const char *name, const char *git_folder, Since since, const char *expected) {
    static char before[1 << 16];
    static char after[1 << 16];
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/changed.c", name);
    read_kept(git_folder, before, sizeof before);

    for (int i = 0; i < 2; i++) {
        check_changes(name, since, expected);
        Tree tree = OPEN(name, NULL);
        tree_free(&tree);
        char *text;
        size_t length;
        Endings endings;
        committed_text(in_folder(path), &text, &length, &endings);
        free(text);
    }

    read_kept(git_folder, after, sizeof after);

    if (strcmp(before, after) != 0) {
        fprintf(stderr, "%s: found\n%sinstead of\n%s", name, after, before);
        CHECK(!"the same");
    }
}

// Another Git may need the index at any time, so looking for changes neither writes to it nor locks it.
static void test_quiet_looks(void) {
    make_repository("quiet");
    COMMIT("quiet");
    make_changes("quiet");
    check_quiet("quiet", "quiet/.git", SINCE_COMMIT, CHANGES);
    check_quiet("quiet/folder", "quiet/.git", SINCE_COMMIT, "*changed.c");
    GIT("quiet", "checkout", "--quiet", "-b", "other");
    GIT("quiet", "commit", "--quiet", "--message=test");
    save_same(LATEST, "quiet");
    check_quiet("quiet", "quiet/.git", SINCE_BRANCH, CHANGES);
    // Git would list those that are only saved again too.
    GIT("quiet", "config", "diff.autoRefreshIndex", "false");
    check_quiet("quiet", "quiet/.git", SINCE_BRANCH, CHANGES);
    write_text("quiet/.git/index.lock", "");
    check_quiet("quiet", "quiet/.git", SINCE_BRANCH, CHANGES);
    CHECK(unlink(in_folder("quiet/.git/index.lock")) == 0);

    // Without an index, all files are new to Git, but it has their old texts.
    CHECK(unlink(in_folder("quiet/.git/index")) == 0);
    check_quiet("quiet", "quiet/.git", SINCE_COMMIT,
                "*changed.c *folder/changed.c *folder/same.c -gone.c *left out/a.c +new.c *same.c *staged.c");

    make_repository("no commits");
    check_quiet("no commits", "no commits/.git", SINCE_COMMIT,
                "+changed.c +folder/changed.c +folder/same.c +gone.c +left out/a.c +same.c +staged.c");
    GIT("no commits", "add", "same.c", "changed.c");
    save_same(LATER, "no commits");
    check_quiet("no commits", "no commits/.git", SINCE_COMMIT,
                "+changed.c +folder/changed.c +folder/same.c +gone.c +left out/a.c +same.c +staged.c");
}

static void test_quiet_looks_elsewhere(void) {
    make_repository("whole");
    COMMIT("whole");
    GIT("whole", "worktree", "add", "--quiet", "--detach", in_folder("linked"));
    make_changes("linked");
    check_quiet("linked", "whole/.git", SINCE_COMMIT, CHANGES);

    GIT(".", "init", "--quiet", in_folder("outer"));
    GIT("outer", "submodule", "--quiet", "add", in_folder("whole"), "inner");
    COMMIT("outer");
    make_changes("outer/inner");
    check_quiet("outer/inner", "outer/.git", SINCE_COMMIT, CHANGES);
    check_quiet("outer", "outer/.git", SINCE_COMMIT, "");
}

static void test_quiet_looks_at_other_indexes(void) {
    make_repository("split");
    COMMIT("split");
    GIT("split", "config", "core.splitIndex", "true");
    // Each write would then add another part.
    GIT("split", "config", "splitIndex.maxPercentChange", "0");
    make_changes("split");
    char *shared = git_line(in_folder("split"), (const char *const[]){"rev-parse", "--shared-index-path", NULL});
    CHECK(shared && *shared);
    free(shared);
    check_quiet("split", "split/.git", SINCE_COMMIT, CHANGES);

    make_repository("sparse");
    COMMIT("sparse");
    GIT("sparse", "sparse-checkout", "set", "--cone", "--sparse-index", "folder");
    char *sparse;
    size_t length;
    // Swan itself never sees it like this.
    const char *const listed[] = {"git", "-C", in_folder("sparse"), "ls-files", "--sparse", "left out", NULL};
    CHECK(platform_filter(listed, "", 0, &sparse, &length) == 0 && strcmp(sparse, "left out/\n") == 0);
    free(sparse);
    make_changes("sparse");
    check_quiet("sparse", "sparse/.git", SINCE_COMMIT, CHANGES);
    // Git needs the whole index again for this one.
    write_at(LATER, "sparse", "left out/a.c", "new");
    check_quiet("sparse", "sparse/.git", SINCE_COMMIT,
                "*changed.c *folder/changed.c -gone.c *left out/a.c +new.c *staged.c");
    // Swan then asks what was added too.
    GIT("sparse", "config", "core.autocrlf", "true");
    check_quiet("sparse", "sparse/.git", SINCE_COMMIT,
                "*changed.c *folder/changed.c -gone.c *left out/a.c +new.c *staged.c");

    // Git would add the folders of a whole index as objects, to make it a sparse one.
    make_repository("narrow");
    COMMIT("narrow");
    GIT("narrow", "sparse-checkout", "set", "--cone", "folder");
    make_changes("narrow");
    GIT("narrow", "add", "folder/changed.c");
    GIT("narrow", "config", "index.sparse", "true");
    check_quiet("narrow", "narrow/.git", SINCE_COMMIT, CHANGES);
    GIT("narrow", "config", "core.autocrlf", "true");
    check_quiet("narrow", "narrow/.git", SINCE_COMMIT, CHANGES);

    make_repository("conflict");
    COMMIT("conflict");
    GIT("conflict", "checkout", "--quiet", "-b", "other");
    write_text("conflict/changed.c", "one");
    COMMIT("conflict");
    GIT("conflict", "checkout", "--quiet", "main");
    write_text("conflict/changed.c", "another");
    COMMIT("conflict");
    const char *const merge[] = {"git", "-C", in_folder("conflict"), "-c", "user.name=test", "-c",
                                 "user.email=test@example.com", "merge", "--quiet", "other", NULL};
    CHECK(!platform_run(merge));
    const char *const conflicts[] = {"diff", "--name-only", "--diff-filter=U", NULL};
    char *unmerged = git_line(in_folder("conflict"), conflicts);
    CHECK(unmerged && strcmp(unmerged, "changed.c") == 0);
    free(unmerged);
    save_same(LATER, "conflict");
    check_quiet("conflict", "conflict/.git", SINCE_COMMIT, "*changed.c");

    make_repository("a \"b\":\\c");
    COMMIT("a \"b\":\\c");
    make_changes("a \"b\":\\c");
    check_quiet("a \"b\":\\c", "a \"b\":\\c/.git", SINCE_COMMIT, CHANGES);

    make_repository("led");
    COMMIT("led");
    make_changes("led");
    CHECK(rename(in_folder("led/.git/index"), in_folder("led/.git/elsewhere")) == 0);
    CHECK(symlink("elsewhere", in_folder("led/.git/index")) == 0);
    check_quiet("led", "led/.git", SINCE_COMMIT, CHANGES);

    // A file with the time of the index can have changed since, without looking any different.
    make_repository("same time");
    GIT("same time", "config", "core.trustctime", "false");
    COMMIT("same time");
    CHECK(utimensat(AT_FDCWD, in_folder("same time/.git/index"),
                    (const struct timespec[]){{EARLIER, 0}, {EARLIER, 0}}, 0) == 0);
    write_at(EARLIER, "same time", "changed.c", "new");
    check_quiet("same time", "same time/.git", SINCE_COMMIT, "*changed.c");
}

static void test_split_folder(void) {
    make_repository("parted");
    COMMIT("parted");
    char git_folder[PATH_MAX];
    snprintf(git_folder, sizeof git_folder, "%s", in_folder("parted/.git"));
    CHECK(git_folder_differs(git_folder) && git_folder_differs(git_folder));
    GIT("parted", "update-index", "--split-index");
    CHECK(git_folder_differs(git_folder) && !git_folder_differs(git_folder));
    char *shared = git_line(in_folder("parted"), (const char *const[]){"rev-parse", "--shared-index-path", NULL});
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/%s", in_folder("parted"), shared);
    free(shared);
    int64_t before = platform_stamp(path).modified;
    check_changes("parted", SINCE_COMMIT, "");
    CHECK(platform_stamp(path).modified != before && !git_folder_differs(git_folder));

    write_text("parted/changed.c", "new");
    GIT("parted", "add", "changed.c");
    CHECK(git_folder_differs(git_folder) && !git_folder_differs(git_folder));
    GIT("parted", "commit", "--quiet", "--message=test");
    CHECK(git_folder_differs(git_folder) && !git_folder_differs(git_folder));
    GIT("parted", "reset", "--quiet", "--soft", "HEAD^");
    CHECK(git_folder_differs(git_folder) && !git_folder_differs(git_folder));
    GIT("parted", "update-ref", "HEAD", "HEAD@{1}");
    CHECK(git_folder_differs(git_folder) && !git_folder_differs(git_folder));
    GIT("parted", "config", "core.autocrlf", "true");
    CHECK(git_folder_differs(git_folder) && !git_folder_differs(git_folder));
    GIT("parted", "update-index", "--no-split-index");
    CHECK(git_folder_differs(git_folder));
    git_folders_forget();
}

static void test_paths_through_link(void) {
    make_repository("led to");
    CHECK(symlink("led to/folder", in_folder("leads")) == 0);
    GitPlace place;
    CHECK(git_open(in_folder("leads"), &place) && strcmp(place.prefix, "folder/") == 0);
    CHECK(strcmp(place.objects, in_folder("led to/folder/../.git/objects")) == 0);
    CHECK(strcmp(place.index, in_folder("led to/folder/../.git/index")) == 0);
    git_close(&place);
    COMMIT("led to");
    make_changes("led to");
    check_quiet("leads", "led to/.git", SINCE_COMMIT, "*changed.c");
}

static void test_path_with_line_break(void) {
    CHECK(mkdir(in_folder("objects\nindex\n"), 0700) == 0);
    make_repository("objects\nindex\n/whole");
    COMMIT("objects\nindex\n/whole");
    GIT("objects\nindex\n/whole", "worktree", "add", "--quiet", "--detach", in_folder("broken"));
    make_changes("broken");
    check_quiet("broken", "objects\nindex\n/whole/.git", SINCE_COMMIT, CHANGES);
}

// As a program does that compresses folders. What is in the file is then beside it.
static void compress(const char *path) {
    struct {
        uint32_t magic;
        uint32_t kind;
        uint64_t size;
        char bytes[3000];
    } packed = {.magic = 0x636d7066, .kind = 3, .bytes = {(char)0xff}};
    char *bytes;
    size_t length;
    FileStamp stamp;
    char error[ERROR_LIMIT];
    CHECK(platform_read(path, &bytes, &length, &stamp, error) && length < sizeof packed.bytes);
    packed.size = length;
    memcpy(packed.bytes + 1, bytes, length);
    free(bytes);
    CHECK(truncate(path, 0) == 0);
    CHECK(setxattr(path, "com.apple.decmpfs", &packed, offsetof(typeof(packed), bytes) + 1 + length, 0,
                   XATTR_SHOWCOMPRESSION) == 0);
    CHECK(chflags(path, UF_COMPRESSED) == 0 && platform_stamp(path).size == (int64_t)length);
}

static void test_compressed_index(void) {
    make_repository("compressed");
    COMMIT("compressed");
    make_changes("compressed");
    compress(in_folder("compressed/.git/index"));
    check_quiet("compressed", "compressed/.git", SINCE_COMMIT, CHANGES);
}

// Git runs these when it writes to the index. The repository can choose them in three ways.
static void test_hooks_of_repository(void) {
    make_repository("hooks");
    COMMIT("hooks");
    make_changes("hooks");
    char program[2 * PATH_MAX];
    snprintf(program, sizeof program, "#!/bin/sh\ntouch '%s'\n", in_folder("hooks/ran"));

    for (int i = 0; i < 3; i++) {
        static const char *const places[] = {"hooks/.git/hooks/post-index-change", "hooks/.git/other/post-index-change",
                                             "hooks/.git/program"};
        write_text(places[i], program);
        CHECK(chmod(in_folder(places[i]), 0700) == 0);

        if (i == 1) {
            GIT("hooks", "config", "core.hooksPath", in_folder("hooks/.git/other"));
        } else if (i == 2) {
            GIT("hooks", "config", "core.hooksPath", "/dev/null");
            GIT("hooks", "config", "hook.own.event", "post-index-change");
            GIT("hooks", "config", "hook.own.command", in_folder(places[i]));
        }

        save_same(LATEST + i, "hooks");
        check_quiet("hooks", "hooks/.git", SINCE_COMMIT, CHANGES);
        CHECK(platform_stamp(in_folder("hooks/ran")).file == 0);

        // It does run when nothing stops it.
        char *output;
        size_t length;
        const char *const unsafe[] = {"git", "-C", in_folder("hooks"), "diff", "--raw", NULL};
        CHECK(platform_filter(unsafe, "", 0, &output, &length) == 0);
        free(output);

        // Older ones don't know the last way.
        const char *const known[] = {"git", "-C", in_folder("hooks"), "hook", "list", "post-index-change", NULL};
        CHECK(platform_stamp(in_folder("hooks/ran")).file != 0 || (i == 2 && !platform_run(known)));
        unlink(in_folder("hooks/ran"));
    }
}

static void check_no_repository(const char *name) {
    Comparison comparison;
    CHECK(compare_files(in_folder(name), SINCE_COMMIT, &comparison) == NO_REPOSITORY && comparison.count == 0);
    comparison_free(&comparison);
}

static void test_locked_index(void) {
    make_repository("locked");
    COMMIT("locked");
    make_changes("locked");
    char index[PATH_MAX];
    snprintf(index, sizeof index, "%s", in_folder("locked/.git/index"));
    CHECK(platform_run((const char *const[]){"chmod", "+a", "everyone deny delete", index, NULL}));
    CHECK(chflags(index, UF_IMMUTABLE) == 0);
    check_quiet("locked", "locked/.git", SINCE_COMMIT, CHANGES);
    CHECK(chflags(index, 0) == 0 && platform_run((const char *const[]){"chmod", "-N", index, NULL}));
    CHECK(chflags(index, UF_IMMUTABLE) == 0);

    // It can still be read, so it isn't missing.
    CHECK(chflags(index, 0) == 0);
    FileStamp stamp = platform_stamp(index);
    CHECK(platform_run((const char *const[]){"chmod", "+a", "everyone deny readsecurity", index, NULL}));
    check_changes("locked", SINCE_COMMIT, CHANGES);
    char *copy = index_copy(index);
    CHECK(copy && platform_stamp(copy).modified == stamp.modified && platform_stamp(copy).size == stamp.size);
    index_copy_delete(copy);
    CHECK(platform_run((const char *const[]){"chmod", "-N", index, NULL}) && chflags(index, UF_IMMUTABLE) == 0);

    // The copy isn't locked, so it can go away again.
    copy = index_copy(index);
    CHECK(copy && platform_stamp(copy).modified == platform_stamp(index).modified);
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s", copy);
    index_copy_delete(copy);
    *strrchr(path, '/') = 0;
    CHECK(platform_stamp(path).file == 0 && chflags(index, 0) == 0);

    // The fault is not that there is no room for a copy.
    CHECK(chmod(index, 0) == 0);
    check_no_repository("locked");
}

// It would fill the disk.
static void test_endless_index(void) {
    make_repository("endless");
    COMMIT("endless");
    CHECK(unlink(in_folder("endless/.git/index")) == 0);
    CHECK(symlink("/dev/zero", in_folder("endless/.git/index")) == 0);
    struct rlimit before;
    CHECK(getrlimit(RLIMIT_FSIZE, &before) == 0);
    CHECK(setrlimit(RLIMIT_FSIZE, &(struct rlimit){1 << 20, before.rlim_max}) == 0);
    check_no_repository("endless");
    CHECK(setrlimit(RLIMIT_FSIZE, &before) == 0);
}

static void check_old_text(const char *name, const char *file, Since since, const char *expected) {
    Comparison comparison;
    CHECK(compare_files(in_folder(name), since, &comparison) == COMPARED);
    CHECK(was(compared(&comparison, file), expected));
    comparison_free(&comparison);
}

// Such a clone only has the texts of the branch that is checked out.
static void test_partial_clone(void) {
    make_repository("complete");
    write_text("complete/changed.c", "first");
    write_text("complete/gone.c", "first");
    write_text("complete/staged.c", "first");
    COMMIT("complete");
    GIT("complete", "config", "uploadpack.allowFilter", "true");
    GIT("complete", "checkout", "--quiet", "-b", "work");
    write_text("complete/changed.c", "second");
    write_text("complete/gone.c", "second");
    write_text("complete/staged.c", "second");
    COMMIT("complete");
    GIT("complete", "checkout", "--quiet", "main");
    char address[PATH_MAX + 8];
    snprintf(address, sizeof address, "file://%s", in_folder("complete"));
    const char *const clone[] = {"env", "GIT_NO_LAZY_FETCH=0", "git", "clone", "--quiet", "--filter=blob:none",
                                 "--branch=work", address, in_folder("partial"), NULL};
    CHECK(platform_run(clone));
    make_changes("partial");
    check_quiet("partial", "partial/.git", SINCE_COMMIT, CHANGES);
    // The two that didn't change on the branch have their old text.
    write_text("partial/left out/a.c", "new");
    check_quiet("partial", "partial/.git", SINCE_BRANCH,
                "*changed.c? *folder/changed.c -gone.c? *left out/a.c +new.c *staged.c?");
    check_old_text("partial", "partial/folder/changed.c", SINCE_BRANCH, "old");
}

static void test_lost_texts(void) {
    make_repository("lost");
    write_text("lost/changed.c", "first");
    write_text("lost/ends.c", "a\r\nb\r\n");
    CHECK(symlink("same.c", in_folder("lost/link")) == 0);
    COMMIT("lost");
    // Git knows by the index that it leaves the line endings of the one that is there alone.
    write_text("lost/.gitattributes", "ends.c text=auto\n\"left out/a.c\" filter=own\n");
    COMMIT("lost");
    write_text("lost/program", "#!/bin/sh\ntouch \"$(dirname \"$0\")/ran\"\ncat\n");
    CHECK(chmod(in_folder("lost/program"), 0700) == 0);
    write_text("lost/.git/info/exclude", "program\n");
    GIT("lost", "config", "filter.own.clean", in_folder("lost/program"));
    make_changes("lost");
    write_at(LATEST, "lost", "staged.c", "new");
    write_at(LATER, "lost", "ends.c", "a\r\nb\r\n");
    write_at(LATER, "lost", "left out/a.c", "old");
    CHECK(unlink(in_folder("lost/link")) == 0 && symlink("same.c", in_folder("lost/link")) == 0);
    lose_object("lost", "HEAD:changed.c");
    lose_object("lost", "HEAD:same.c");
    static const char expected[] = "*changed.c? *folder/changed.c -gone.c +new.c *staged.c";
    check_quiet("lost", "lost/.git", SINCE_COMMIT, expected);
    check_old_text("lost", "lost/folder/changed.c", SINCE_COMMIT, "old");
    check_quiet("lost/folder", "lost/.git", SINCE_COMMIT, "*changed.c");
    CHECK(platform_stamp(in_folder("lost/ran")).file == 0);
    // It does run when nothing stops it.
    GIT("lost", "ls-files", "--modified");
    CHECK(platform_stamp(in_folder("lost/ran")).file != 0);

    // The sidebar needs no old texts, and the bars only that of their file.
    Tree tree = OPEN("lost", NULL);
    CHECK(state(&tree, "lost/changed.c") == GIT_CHANGED && state(&tree, "lost/same.c") == GIT_SAME);
    tree_free(&tree);
    check_committed("lost/changed.c", NULL);
    check_committed("lost/staged.c", "old");

    // Without its folders, a commit can't be compared with anything.
    lose_object("lost", "HEAD^{tree}");
    check_no_repository("lost");
}

static void check_like_disk(const Tree *tree, const char *top) {
    Tree read = tree_copy(tree);
    tree_refresh(&read, top);
    CHECK(read.count == tree->count);

    for (size_t i = 0; i < tree->count; i++) {
        const TreeRow *row = &tree->rows[i];
        const TreeRow *other = &read.rows[i];
        CHECK(strcmp(row->path, other->path) == 0 && row->path_hash == other->path_hash && row->depth == other->depth);
        CHECK(row->folder == other->folder && row->open == other->open && row->file == other->file);
        CHECK(row->selected == other->selected);
    }

    tree_free(&read);
}

static const char *random_path(uint64_t *random) {
    static const char *const parents[] = {"", "a/", "B/", "a/B/", "B/a/", "a/B/a/"};
    static const char *const names[] = {"a", "a", "B", "B", "a b", "z.c", "Z2", ".x", ".git", "\xC3\xA9", "10", "9"};
    char name[64];
    snprintf(name, sizeof name, "rows/%s%s", parents[random_number(random) % 6], names[random_number(random) % 12]);

    return in_folder(name);
}

static void test_own_changes(uint64_t seed) {
    uint64_t random = seed;
    write_text("rows/first", "");
    const char *top = in_folder("rows");
    char own[PATH_MAX];
    snprintf(own, sizeof own, "%s", top);
    Tree tree = OPEN("rows", NULL);
    char error[ERROR_LIMIT];

    for (int step = 0; step < 300; step++) {
        const char *from = random_path(&random);
        const char *to = random_path(&random);
        size_t length = strlen(from);

        switch (random_number(&random) % 6) {
        case 0:
            if (platform_new_file(to, error)) {
                tree_add(&tree, own, to);
            }
            break;
        case 1:
            if (platform_new_folder(to, error)) {
                tree_add(&tree, own, to);
            }
            break;
        case 2:
            if (platform_erase(from, error)) {
                tree_remove(&tree, &from, 1);
            }
            break;
        case 3:
            if (strncmp(from, to, length) != 0 && platform_rename(from, to, error)) {
                tree_move(&tree, own, from, to);
            }
            break;
        default:
            if (tree.count > 0) {
                size_t index = random_number(&random) % tree.count;
                tree.rows[index].selected = !tree.rows[index].selected;

                if (tree.rows[index].open) {
                    tree_close(&tree, index);
                } else if (tree.rows[index].folder) {
                    CHECK(tree_open(&tree, index, error));
                }
            }
        }

        check_like_disk(&tree, own);
    }

    tree_free(&tree);
    CHECK(platform_erase(own, error));
}

int main(int count, char **arguments) {
    CHECK(count > 1 && realpath(arguments[1], folder));
    CHECK(setenv("HOME", folder, 1) == 0 && unsetenv("XDG_CONFIG_HOME") == 0);
    // Git sets this for the editor it opens.
    CHECK(setenv("GIT_DIR", "/nowhere", 1) == 0);
    test_rules();
    test_repositories_inside();
    test_ignored_paths();
    test_states();

    for (uint64_t seed = 1; seed <= 20; seed++) {
        test_own_changes(seed);
    }

    test_filters_of_repository();
    test_no_repository();
    test_committed();
    test_comparison();
    test_old_texts();
    test_long_hashes();
    test_large_index();
    test_conversions();
    test_endings(count > 2 ? strtoull(arguments[2], NULL, 10) : 4);
    test_large_texts_in_index();
    test_lost_text_in_index();
    test_program_of_repository();
    test_missing_text();
    test_quiet_looks();
    test_quiet_looks_elsewhere();
    test_quiet_looks_at_other_indexes();
    test_split_folder();
    test_paths_through_link();
    test_path_with_line_break();
    test_compressed_index();
    test_hooks_of_repository();
    test_locked_index();
    test_endless_index();
    test_partial_clone();
    test_lost_texts();
    printf("tracking: passed\n");
}
