#include "examples.h"

#include "language/syntax/headers.h"

#include <dispatch/dispatch.h>
#include <dirent.h>

typedef enum {
    WORKS_NOWHERE, // Often because it needs another header first.
    WORKS_IN_OBJC,
    WORKS_IN_C,
} Works;

typedef struct {
    char *name;
    Works works;
} Framework;

typedef struct {
    const char *sdk;
    Framework *items;
    size_t count;
} Frameworks;

void platform_redraw(void) {
}

void platform_background(void (*work)(void *), void (*done)(void *), void *context) {
    work(context);
    done(context);
}

char *platform_resource(const char *name) {
    char path[64];
    snprintf(path, sizeof path, "build/%s", name);

    return strdup(path);
}

static bool compiles(const char *sdk, const char *language, const char *name) {
    char text[600];
    snprintf(text, sizeof text, "#import <%s/%s.h>\n", name, name);
    char *output;
    size_t length;
    const char *const arguments[] = {"clang", "-fsyntax-only", "-w", "-isysroot", sdk, "-x", language, "-", NULL};
    int result = platform_filter(arguments, text, strlen(text), &output, &length);
    free(output);
    CHECK(result >= 0);

    return result == 0;
}

static void ask_clang(void *context, size_t i) {
    const Frameworks *found = context;
    Framework *framework = &found->items[i];

    if (compiles(found->sdk, "c", framework->name)) {
        framework->works = WORKS_IN_C;
    } else if (compiles(found->sdk, "objective-c", framework->name)) {
        framework->works = WORKS_IN_OBJC;
    }
}

static int by_name(const void *a, const void *b) {
    return strcmp(((const Framework *)a)->name, ((const Framework *)b)->name);
}

static Frameworks find_frameworks(const char *folder) {
    static const char ending[] = ".framework";
    Frameworks found = {0};
    DIR *names = opendir(folder);
    CHECK(names);

    for (struct dirent *entry; (entry = readdir(names));) {
        size_t length = strlen(entry->d_name);

        if (length < sizeof ending || strcmp(entry->d_name + length - (sizeof ending - 1), ending) != 0) {
            continue;
        }

        char *name = strndup(entry->d_name, length - (sizeof ending - 1));
        char header[PATH_MAX];
        snprintf(header, sizeof header, "%s/%s/Headers/%s.h", folder, entry->d_name, name);

        if (access(header, F_OK) != 0) {
            free(name);
            continue;
        }

        found.items = realloc(found.items, (found.count + 1) * sizeof *found.items);
        CHECK(found.items);
        found.items[found.count++] = (Framework){.name = name};
    }

    closedir(names);
    qsort(found.items, found.count, sizeof *found.items, by_name);

    return found;
}

// Swan reads a header without knowing which SDK it is for. If it learns to, tell it here.
static Works read_by_swan(const char *name) {
    char text[600];
    snprintf(text, sizeof text, "#import <%s/%s.h>\n", name, name);
    const Language *language = language_in_bytes("/check/a.h", text, strlen(text));
    CHECK(language);

    return strcmp(language->name, "objc") == 0 ? WORKS_IN_OBJC : WORKS_IN_C;
}

static bool clang_says(const Frameworks *found, const char *name, Works works) {
    for (size_t i = 0; i < found->count; i++) {
        if (strcmp(found->items[i].name, name) == 0) {
            return found->items[i].works == works;
        }
    }

    return false;
}

static bool check_sdk(const char *folder) {
    char sdk[PATH_MAX];
    snprintf(sdk, sizeof sdk, "%s", folder);
    char *end = strstr(sdk, "/System/Library/Frameworks");
    CHECK(end);
    *end = 0;
    const char *label = strrchr(sdk, '/') + 1;
    Frameworks found = find_frameworks(folder);
    found.sdk = sdk;
    dispatch_apply_f(found.count, DISPATCH_APPLY_AUTO, &found, ask_clang);

    // Otherwise it is clang that doesn't work here, and nothing would be compared.
    CHECK(clang_says(&found, "CoreFoundation", WORKS_IN_C) && clang_says(&found, "Foundation", WORKS_IN_OBJC));
    size_t judged = 0;
    size_t wrong = 0;

    for (size_t i = 0; i < found.count; i++) {
        Framework framework = found.items[i];

        if (framework.works != WORKS_NOWHERE) {
            judged++;

            if (read_by_swan(framework.name) != framework.works) {
                wrong++;
                printf("%s: %s %s\n", label, framework.name,
                       framework.works == WORKS_IN_C ? "works in C, but Swan reads it as Objective-C"
                                                     : "only works in Objective-C, but Swan reads it as C");
            }
        }

        free(framework.name);
    }

    free(found.items);
    printf("%s: %zu of %zu right, and clang can't read %zu others\n", label, judged - wrong, judged,
           found.count - judged);

    return wrong == 0;
}

int main(int count, char **arguments) {
    CHECK(count > 1);
    use_languages(arguments[1]);
    char *folders[FRAMEWORK_FOLDERS];
    int folder_count = platform_frameworks(folders);
    int checked = 0;
    bool right = true;

    for (int i = 0; i < folder_count; i++) {
        if (platform_is_folder(folders[i])) {
            right = check_sdk(folders[i]) && right;
            checked++;
        }

        free(folders[i]);
    }

    CHECK(checked > 0);

    return right ? 0 : 1;
}
