#include "examples.h"

#include "language/syntax/install.h"
#include "language/syntax/languages.h"

static int installed_count;

void platform_background(void (*work)(void *), void (*done)(void *), void *context) {
    work(context);
    done(context);
}

void platform_redraw(void) {
}

char *platform_resource(const char *name) {
    char path[64];
    snprintf(path, sizeof path, "build/%s", name);

    return strdup(path);
}

static void installed(void) {
    installed_count++;
}

static void progress(size_t current, size_t count) {
    if (current < count) {
        printf("languages: installing %s\n", languages_all(&count)[current].name);
    }
}

int main(int count, char **arguments) {
    CHECK(count > 1);
    use_languages(arguments[1]);
    install_languages(installed, progress);
    size_t languages;
    Language *all = languages_all(&languages);
    CHECK(languages > 0);

    for (size_t i = 0; i < languages; i++) {
        CHECK(all[i].installed);
    }

    printf("languages: installed %d of %zu\n", installed_count, languages);
}
