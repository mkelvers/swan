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

static void installed(void) {
    installed_count++;
}

int main(int count, char **arguments) {
    CHECK(count > 1);
    use_languages(arguments[1]);
    install_languages(installed);
    size_t languages;
    Language *all = languages_all(&languages);
    CHECK(languages > 0);

    for (size_t i = 0; i < languages; i++) {
        CHECK(all[i].installed);
    }

    printf("languages: installed %d of %zu\n", installed_count, languages);
}
