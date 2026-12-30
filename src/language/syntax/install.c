#include "install.h"

#include "editor/text/allocate.h"
#include "languages.h"
#include "platform/platform.h"

#include <string.h>

typedef struct {
    size_t index;
    Language *language;
    GrammarSource source;
    bool succeeded;
    void (*installed)(void);
    void (*progress)(size_t current, size_t count);
} Job;

static bool fetch(const GrammarSource *source, const char *folder) {
    const char *const start[] = {"git", "init", "--quiet", folder, NULL};
    const char *const fetch[] = {"git",     "-C", folder,      "fetch",          "--quiet",
                                 "--depth=1", "--", source->git, source->revision, NULL};
    const char *const checkout[] = {"git", "-C", folder, "checkout", "--quiet", "--detach", "FETCH_HEAD", NULL};

    return platform_run(start) && platform_run(fetch) && platform_run(checkout);
}

static bool compile(const char *source, const char *library) {
    char *folder = path_join(source, "src");
    char *parser = path_join(folder, "parser.c");
    char *scanner = path_join(folder, "scanner.c");
    bool has_scanner = platform_stamp(scanner).file != 0;
    const char *const arguments[] = {"cc", "-shared", "-fPIC", "-O2",  "-w",
                                     "-I", folder,    "-o",    library, parser, has_scanner ? scanner : NULL, NULL};
    bool succeeded = platform_run(arguments);
    free(folder);
    free(parser);
    free(scanner);

    return succeeded;
}

static bool copy(const char *from, const char *to) {
    char *bytes;
    size_t length;
    FileStamp stamp;
    char error[ERROR_LIMIT];

    if (!platform_read(from, &bytes, &length, &stamp, error)) {
        return false;
    }

    Buffer *text = buffer_new(bytes, length);
    bool succeeded = platform_write(to, WRITE_DOCUMENT, "", 0, text, &stamp, error);
    buffer_free(text);

    return succeeded;
}

// Not every grammar has rules. In a repository with several, they may be at the top.
static bool copy_rules(const char *source, const char *top, const char *folder) {
    char *from = path_join(source, "queries/" RULES_FILE);
    char *to = path_join(folder, RULES_FILE);

    if (platform_stamp(from).file == 0) {
        free(from);
        from = path_join(top, "queries/" RULES_FILE);
    }

    bool succeeded = platform_stamp(from).file == 0 || copy(from, to);
    free(from);
    free(to);

    return succeeded;
}

static bool install(const Language *language, const GrammarSource *grammar, const char *temporary) {
    if (!fetch(grammar, temporary) || !platform_make_folder(language->folder)) {
        return false;
    }

    char *source = path_join(temporary, grammar->path ? grammar->path : ".");
    char *beside = duplicate(language->folder);
    *strrchr(beside, '/') = 0;
    char *unfinished = path_join(beside, strrchr(temporary, '/') + 1);
    char *parser = path_join(language->folder, PARSER_FILE);

    // The parser arrives last and all at once, because a language that has one counts as installed.
    bool succeeded = copy_rules(source, temporary, language->folder) && compile(source, unfinished) &&
                     platform_move(unfinished, parser);

    if (succeeded) {
        // The system checks a new library for a tenth of a second, which opening a file shouldn't have to wait for.
        char error[ERROR_LIMIT];
        platform_load(parser, "", error);
    } else {
        platform_delete(unfinished);
    }

    free(source);
    free(beside);
    free(unfinished);
    free(parser);

    return succeeded;
}

static void run(void *context) {
    Job *job = context;
    char *temporary = platform_temporary_folder();

    if (temporary) {
        job->succeeded = install(job->language, &job->source, temporary);
        platform_delete_folder(temporary);
        free(temporary);
    }
}

static void install_next(Job *job);

static void done(void *context) {
    Job *job = context;

    if (job->succeeded) {
        job->language->installed = true;
        job->installed();
    } else {
        language_report(job->language, "Couldn't install its grammar.");
    }

    job->index++;
    install_next(job);
}

static void install_next(Job *job) {
    size_t count;
    Language *languages = languages_all(&count);

    while (job->index < count && languages[job->index].installed) {
        job->index++;
    }

    if (job->index == count) {
        void (*progress)(size_t current, size_t count) = job->progress;
        free(job);
        progress(count, count);
        return;
    }

    job->language = &languages[job->index];
    job->succeeded = false;
    job->progress(job->index, count);
    language_source(job->language, &job->source);
    platform_background(run, done, job);
}

void install_languages(void (*installed)(void), void (*progress)(size_t current, size_t count)) {
    Job *job = allocate(sizeof *job);
    *job = (Job){.installed = installed, .progress = progress};
    install_next(job);
}
