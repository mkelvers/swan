#include "test.h"

#include "sidebar/ignored.h"

#include <limits.h>
#include <sys/stat.h>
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

    find_ignored(&tree, in_folder(name));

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
    find_ignored(&tree, in_folder("one"));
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
    find_ignored(&tree, in_folder("two"));
    CHECK(is_ignored(&tree, "two/b.c") && is_ignored(&tree, "two/module/b.log"));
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
    find_ignored(&tree, in_folder("plain"));
    CHECK(!is_ignored(&tree, "plain/repository/b"));
    CHECK(setenv("PATH", path, 1) == 0);
    free(path);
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

int main(int count, char **arguments) {
    CHECK(count > 1 && realpath(arguments[1], folder));
    CHECK(setenv("HOME", folder, 1) == 0 && unsetenv("XDG_CONFIG_HOME") == 0);
    // Git sets this for the editor it opens.
    CHECK(setenv("GIT_DIR", "/nowhere", 1) == 0);
    test_rules();
    test_repositories_inside();
    test_no_repository();
    test_program_of_repository();
    printf("ignored: passed\n");
}
