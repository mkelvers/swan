#include "fake_platform.h"

#include "test.h"

#include <time.h>
#include <unistd.h>

FakeState fake;

typedef struct {
    char path[256];
    char target[256];
    char *bytes;
    size_t length;
    FileStamp stamp;
} FakeFile;

typedef struct {
    const char *path;
    const char *target;
} FolderLink;

typedef struct {
    void (*work)(void *);
    void (*done)(void *);
    void *context;
} Job;

typedef struct {
    double due;
    void (*callback)(void *);
    void *context;
} Timer;

enum { FOLDER_LINK_LIMIT = 8, JOB_LIMIT = 64, TIMER_LIMIT = 4096, ANSWER_LIMIT = 16 };

static FakeFile files[FILE_LIMIT];
static FolderLink folder_links[FOLDER_LINK_LIMIT];
static size_t folder_link_count;
static Job jobs[JOB_LIMIT];
static size_t job_count;
static Timer timers[TIMER_LIMIT];
static size_t timer_count;
static int answers[ANSWER_LIMIT];
static size_t answer_count;
static const char *chosen_path;
static double now;

struct PlatformProcess {
    void (*output)(void *context, const char *bytes, size_t length);
    void (*ended)(void *context);
    void *context;
    char *received;
    size_t length;
};

struct PlatformWatch {
    char folder[256];
    void (*changed)(void *context, const char *path);
    void *context;
};

static PlatformWatch watches[3];
static PlatformProcess *program;
static int64_t next_stamp = 1;

void fake_reset(void) {
    for (size_t i = 0; i < FILE_LIMIT; i++) {
        free(files[i].bytes);
    }

    memset(files, 0, sizeof files);
    folder_link_count = 0;
    CHECK(job_count == 0);
    CHECK(!fake.watched[0] && !watches[0].changed && !watches[1].changed && !watches[2].changed);
    timer_count = 0;
    answer_count = 0;
    chosen_path = NULL;
    fake = (FakeState){0};
}

static void follow_folders(const char *path, char target[256]) {
    snprintf(target, 256, "%s", path);

    for (size_t i = 0; i < folder_link_count;) {
        size_t length = strlen(folder_links[i].path);

        if (strncmp(target, folder_links[i].path, length) == 0 && (target[length] == '/' || !target[length])) {
            char rest[256];
            snprintf(rest, sizeof rest, "%s", target + length);
            CHECK(snprintf(target, 256, "%s%s", folder_links[i].target, rest) < 256);
            i = 0;
        } else {
            i++;
        }
    }
}

static bool same_name(const char *one, const char *other, size_t length) {
    return (fake.ignores_case ? strncasecmp(one, other, length) : strncmp(one, other, length)) == 0;
}

static FakeFile *file_at(const char *given) {
    char path[256];
    follow_folders(given, path);

    for (size_t i = 0; i < FILE_LIMIT; i++) {
        if (files[i].bytes && same_name(files[i].path, path, sizeof path)) {
            return &files[i];
        }
    }

    return NULL;
}

static void store(const char *path, char *bytes, size_t length) {
    FakeFile *file = file_at(path);

    for (size_t i = 0; !file && i < FILE_LIMIT; i++) {
        file = files[i].bytes ? NULL : &files[i];
    }

    CHECK(file);
    free(file->bytes);
    follow_folders(path, file->path);
    file->target[0] = 0;
    file->bytes = bytes;
    file->length = length;
    file->stamp = (FileStamp){.file = next_stamp, .size = (int64_t)length, .modified = next_stamp};
    next_stamp++;
}

void fake_file_bytes(const char *path, const char *bytes, size_t length) {
    char *copy = calloc(length + 1, 1);
    memcpy(copy, bytes, length);
    store(path, copy, length);
}

void fake_file(const char *path, const char *text) {
    fake_file_bytes(path, text, strlen(text));
}

void fake_rewrite(const char *path, const char *text) {
    int64_t file = file_at(path)->stamp.file;
    fake_file(path, text);
    file_at(path)->stamp.file = file;
}

void fake_link(const char *path, const char *target) {
    fake_file(path, file_at(target)->bytes);
    FakeFile *link = file_at(path);
    link->stamp = file_at(target)->stamp;
    snprintf(link->target, sizeof link->target, "%s", target);
}

void fake_folder_link(const char *path, const char *target) {
    CHECK(folder_link_count < FOLDER_LINK_LIMIT);
    folder_links[folder_link_count++] = (FolderLink){path, target};
}

void fake_remove_folder_links(void) {
    folder_link_count = 0;
}

const char *fake_contents(const char *path) {
    FakeFile *file = file_at(path);

    return file ? file->bytes : NULL;
}

const char *fake_path(size_t index) {
    return files[index].bytes ? files[index].path : NULL;
}

bool fake_finish_one(void) {
    if (job_count == 0 || fake.busy) {
        return false;
    }

    size_t next = fake.newest_first ? job_count - 1 : 0;
    Job job = jobs[next];
    job_count--;
    memmove(jobs + next, jobs + next + 1, (job_count - next) * sizeof *jobs);
    job.work(job.context);

    if (fake.before_shown) {
        void (*happens)(void) = fake.before_shown;
        fake.before_shown = NULL;
        happens();
    }

    now += fake.show_seconds;
    job.done(job.context);

    return true;
}

void fake_finish_begun(void) {
    for (size_t i = job_count; i > 0 && fake_finish_one(); i--) {
    }
}

void fake_finish_work(void) {
    while (fake_finish_one()) {
    }
}

void fake_wait(double seconds) {
    double end = now + seconds;

    for (;;) {
        fake_finish_work();
        size_t next = timer_count;

        for (size_t i = 0; i < timer_count; i++) {
            bool sooner = next == timer_count || timers[i].due < timers[next].due;
            next = timers[i].due <= end && sooner ? i : next;
        }

        if (next == timer_count) {
            break;
        }

        Timer timer = timers[next];
        timers[next] = timers[--timer_count];
        now = timer.due;
        timer.callback(timer.context);
    }

    now = end;
}

void fake_answer(int button) {
    CHECK(answer_count < ANSWER_LIMIT);
    answers[answer_count++] = button;
}

void fake_forget_answers(void) {
    answer_count = 0;
}

void fake_choose(const char *path) {
    chosen_path = path;
}

FontSize platform_font(float points, float scale) {
    CHECK(scale > 0);

    return (FontSize){points * 0.6f, points * 1.5f};
}

void platform_redraw(void) {
    fake.redraws++;
}

void platform_title(const char *path, bool modified) {
    snprintf(fake.title, sizeof fake.title, "%s", path ? path : "");
    fake.modified = modified;
}

void platform_appearance(Appearance appearance) {
    fake.appearance = appearance;
    fake.appearances++;
}

void platform_show_start(void) {
    platform_title(NULL, false);
    fake.start_shown = true;
}

void platform_hide_start(void) {
    fake.start_shown = false;
}

char *platform_paste(size_t *length) {
    if (fake.clipboard_length == 0) {
        return NULL;
    }

    *length = fake.clipboard_length;
    char *text = malloc(*length);
    memcpy(text, fake.clipboard, *length);

    return text;
}

void platform_copy(const char *text, size_t length) {
    fake.clipboard_length = length < sizeof fake.clipboard - 1 ? length : sizeof fake.clipboard - 1;
    memcpy(fake.clipboard, text, fake.clipboard_length);
    fake.clipboard[fake.clipboard_length] = 0;
    fake.pasted_count = 0;
}

void platform_copy_files(const char *const *paths, size_t count, bool cut) {
    CHECK(count <= FILE_LIMIT);
    fake.clipboard_length = 0;
    fake.pasted_count = count;
    fake.pasted_cut = cut;

    for (size_t i = 0; i < count; i++) {
        snprintf(fake.pasted[i], sizeof fake.pasted[i], "%s", paths[i]);
    }
}

bool platform_has_files(void) {
    return fake.pasted_count > 0;
}

char **platform_paste_files(size_t *count, bool *cut) {
    *count = fake.pasted_count;
    *cut = fake.pasted_cut;

    if (*count == 0) {
        return NULL;
    }

    char **paths = malloc(*count * sizeof *paths);

    for (size_t i = 0; i < *count; i++) {
        paths[i] = strdup(fake.pasted[i]);
    }

    return paths;
}

static char *take_choice(void) {
    char *path = chosen_path ? strdup(chosen_path) : NULL;
    chosen_path = NULL;

    return path;
}

char *platform_choose_open(const char *folder) {
    snprintf(fake.chosen_in, sizeof fake.chosen_in, "%s", folder ? folder : "");
    return take_choice();
}

char *platform_choose_save(const char *folder, const char *suggested) {
    CHECK(suggested);

    if (fake.while_choosing) {
        fake.while_choosing();
    }

    snprintf(fake.chosen_in, sizeof fake.chosen_in, "%s", folder ? folder : "");

    return take_choice();
}

int platform_ask(const char *title, const char *detail, const char *const *buttons, int count) {
    CHECK(detail && buttons);
    fake.questions++;
    snprintf(fake.last_question, sizeof fake.last_question, "%s", title);
    snprintf(fake.last_detail, sizeof fake.last_detail, "%s", detail);

    if (fake.while_asking) {
        void (*happens)(void) = fake.while_asking;
        fake.while_asking = NULL;
        happens();
    }

    if (fake.answers) {
        return fake.answers(title, detail, count);
    }

    if (count == 1) {
        return 0;
    }

    if (answer_count == 0) {
        fprintf(stderr, "unexpected question: %s\n", title);
        abort();
    }

    int answer = answers[0];
    answer_count--;
    memmove(answers, answers + 1, answer_count * sizeof *answers);

    return answer;
}

static bool in_home(const char *path) {
    const char *home = getenv("HOME");

    return strncmp(path, home, strlen(home)) == 0;
}

// Every server that Swan can download is there already, with version 1.
static const char *server_file(const char *path) {
    bool there = !fake.programs_missing && in_home(path) && strstr(path, "/Swan/Servers/");

    return !there ? NULL : strstr(path, ".versions") ? "1\n\n" : "";
}

static const char *inside_folder(const char *folder, const char *path) {
    size_t length = strlen(folder);
    length -= length > 0 && folder[length - 1] == '/';

    return same_name(path, folder, length) && path[length] == '/' ? path + length + 1 : NULL;
}

static bool is_locked(const char *path) {
    const char *rest = fake.locked ? inside_folder(fake.locked, path) : NULL;

    return rest && *rest;
}

bool platform_is_missing(const char *path) {
    return !is_locked(path) && platform_stamp(path).file == 0;
}

FileStamp platform_stamp(const char *path) {
    FakeFile *file = file_at(path);
    fake.stamps++;

    if (is_locked(path)) {
        return (FileStamp){0};
    }

    if (!file && server_file(path)) {
        return (FileStamp){.file = 1};
    }

    if (!file && in_home(path)) {
        return (FileStamp){.file = access(path, F_OK) == 0};
    }

    if (file || !platform_is_folder(path)) {
        FileStamp stamp = file ? file->stamp : (FileStamp){0};
        stamp.shared = file && fake.shared && strcmp(fake.shared, path) == 0;
        return stamp;
    }

    char folder[256];
    follow_folders(path, folder);
    int64_t number = 1;

    for (const char *c = folder; *c; c++) {
        number = (number * 31 + (unsigned char)*c) % 1000000007;
    }

    return (FileStamp){.file = -1 - number};
}

char *platform_resolve(const char *path) {
    char target[256];
    fake.resolved++;
    follow_folders(path, target);
    FakeFile *file = file_at(target);

    if (is_locked(target)) {
        return NULL;
    }

    return strdup(file && file->target[0] ? file->target : target);
}

bool platform_is_folder(const char *path) {
    char folder[256];
    follow_folders(path, folder);
    bool found = fake.folder && strcmp(fake.folder, folder) == 0;

    for (size_t i = 0; !found && i < FILE_LIMIT; i++) {
        found = files[i].bytes && inside_folder(folder, files[i].path);
    }

    return found;
}

bool platform_is_link(const char *path) {
    const FakeFile *file = file_at(path);
    bool link = file && *file->target;

    for (size_t i = 0; !link && i < folder_link_count; i++) {
        link = strcmp(folder_links[i].path, path) == 0;
    }

    return link;
}

static void add_entry(FolderEntry *entries, size_t *count, const char *name, size_t length, bool folder, int64_t file) {
    for (size_t i = 0; i < *count; i++) {
        if (strlen(entries[i].name) == length && memcmp(entries[i].name, name, length) == 0) {
            return;
        }
    }

    entries[(*count)++] = (FolderEntry){strndup(name, length), folder, file, false};
}

bool platform_list(const char *path, FolderEntry **entries, size_t *count, char error[ERROR_LIMIT]) {
    char folder[256];
    follow_folders(path, folder);

    if (!platform_is_folder(path) || (fake.unreadable && strcmp(fake.unreadable, folder) == 0)) {
        snprintf(error, ERROR_LIMIT, "You don’t have permission.");
        return false;
    }

    *entries = malloc((FILE_LIMIT + FOLDER_LINK_LIMIT) * sizeof **entries);
    *count = 0;
    fake.lists++;

    for (size_t i = 0; i < FILE_LIMIT; i++) {
        const char *rest = files[i].bytes ? inside_folder(folder, files[i].path) : NULL;

        if (rest && *rest) {
            size_t length = strcspn(rest, "/");
            char inner[256];
            snprintf(inner, sizeof inner, "%.*s", (int)(rest + length - files[i].path), files[i].path);
            add_entry(*entries, count, rest, length, rest[length] == '/', platform_stamp(inner).file);
        }
    }

    for (size_t i = 0; i < folder_link_count; i++) {
        const char *name = inside_folder(folder, folder_links[i].path);

        if (name && !strchr(name, '/')) {
            add_entry(*entries, count, name, strlen(name), true, 0);
        }
    }

    return true;
}

// Swan can't start without these, so they are the real ones.
static bool is_real(const char *path) {
    static const char *const folders[] = {"/swan/recipes/", "/swan/themes/", "/swan/keys/"};

    for (size_t i = 0; i < sizeof folders / sizeof *folders; i++) {
        if (strncmp(path, folders[i], strlen(folders[i])) == 0) {
            return true;
        }
    }

    return false;
}

bool platform_read(const char *path, char **bytes, size_t *length, FileStamp *stamp, char error[ERROR_LIMIT]) {
    FakeFile *file = file_at(path);

    if (!file && server_file(path)) {
        char now_text[32];
        snprintf(now_text, sizeof now_text, "%lld", (long long)time(NULL));
        *bytes = strdup(strstr(path, "/checked") ? now_text : server_file(path));
        *length = strlen(*bytes);
        return true;
    }

    if (!file && in_home(path) && access(path, F_OK) == 0) {
        *bytes = read_file(path, length);
        return true;
    }

    if (!file && is_real(path)) {
        char real[256];
        snprintf(real, sizeof real, "build/%s", path + strlen("/swan/"));
        *bytes = access(real, F_OK) == 0 ? read_file(real, length) : NULL;

        if (!*bytes) {
            snprintf(error, ERROR_LIMIT, "%s is missing.", real);
        }

        return *bytes;
    }

    // The real icons take long to read, and most tests don't need them.
    if (!file && strncmp(path, "/swan/", 6) == 0) {
        *bytes = strdup("{}");
        *length = 2;
        return true;
    }

    if (fake.while_reading) {
        void (*happen)(void) = fake.while_reading;
        fake.while_reading = NULL;
        happen();
    }

    if (!file || is_locked(path) || (fake.unreadable && strcmp(fake.unreadable, path) == 0)) {
        snprintf(error, ERROR_LIMIT, file ? "You aren't allowed to." : "No such file.");
        return false;
    }

    *bytes = malloc(file->length + 1);
    memcpy(*bytes, file->bytes, file->length);
    *length = file->length;
    *stamp = file->stamp;

    return true;
}

static void parent_of(const char *path, char folder[256]) {
    snprintf(folder, 256, "%s", path);
    *strrchr(folder, '/') = 0;
}

bool platform_write(const char *path, WriteKind kind, const char *prefix, size_t prefix_length, const Buffer *text,
                    FileStamp *stamp, char error[ERROR_LIMIT]) {
    if ((fake.writes_fail && kind <= WRITE_SHARED) || (fake.copies_fail && kind == WRITE_COPY)) {
        snprintf(error, ERROR_LIMIT, "The disk is full.");
        return false;
    }

    char folder[256];
    parent_of(path, folder);

    if (kind <= WRITE_SHARED && !in_home(path) && *folder && !platform_is_folder(folder)) {
        snprintf(error, ERROR_LIMIT, "The folder no longer exists.");
        return false;
    }

    size_t length = prefix_length + buffer_length(text);
    char *bytes = calloc(length + 1, 1);
    memcpy(bytes, prefix, prefix_length);
    buffer_read(text, 0, buffer_length(text), bytes + prefix_length);

    if (kind == WRITE_SHARED) {
        void (*happens)(void) = fake.before_shared;
        fake.shared_writes++;
        fake.before_shared = NULL;

        if (happens) {
            happens();
        }
    }

    bool stops = kind == WRITE_SHARED && fake.shared_fails;
    bytes[stops ? length / 2 : length] = 0;
    store(path, bytes, stops ? length / 2 : length);
    *stamp = platform_stamp(path);

    if (stops) {
        snprintf(error, ERROR_LIMIT, "The disk is full.");
        return false;
    }

    return true;
}

void platform_delete(const char *path) {
    FakeFile *file = file_at(path);

    if (file) {
        free(file->bytes);
        *file = (FakeFile){0};
    }
}

static bool may_put(const char *path, char error[ERROR_LIMIT]) {
    char folder[256];
    parent_of(path, folder);
    const char *problem = fake.changes_fail                                ? "You don’t have permission."
                          : file_at(path) || platform_is_folder(path)      ? "The name is already taken."
                          : *folder && !platform_is_folder(folder)         ? "The file or its folder no longer exists."
                                                                           : NULL;
    snprintf(error, ERROR_LIMIT, "%s", problem ? problem : "");

    return !problem;
}

bool platform_new_file(const char *path, char error[ERROR_LIMIT]) {
    bool may = may_put(path, error);

    if (may) {
        fake_file(path, "");
    }

    return may;
}

bool platform_new_folder(const char *path, char error[ERROR_LIMIT]) {
    char empty[256];
    CHECK(snprintf(empty, sizeof empty, "%s/", path) < 256);
    bool may = may_put(path, error);

    if (may) {
        fake_file(empty, "");
    }

    return may;
}

static void keep_parent(const char *path) {
    char folder[256];
    parent_of(path, folder);

    if (*folder && !platform_is_folder(folder)) {
        strcat(folder, "/");
        fake_file(folder, "");
    }
}

static bool put(const char *from, const char *given, bool copy, char error[ERROR_LIMIT]) {
    char to[256];
    follow_folders(given, to);
    bool taken[FILE_LIMIT];
    bool found = false;

    bool renames_itself = fake.ignores_case && !fake.changes_fail && !copy && strcasecmp(from, to) == 0;

    if (!renames_itself && !may_put(to, error)) {
        return false;
    }

    for (size_t i = 0; i < FILE_LIMIT; i++) {
        taken[i] = files[i].bytes && (same_name(files[i].path, from, sizeof files[i].path) || inside_folder(from, files[i].path));
        found |= taken[i];
    }

    if (!found || inside_folder(from, to)) {
        snprintf(error, ERROR_LIMIT, "The file or its folder no longer exists.");
        return false;
    }

    for (size_t i = 0; i < FILE_LIMIT; i++) {
        if (!taken[i]) {
            continue;
        }

        char path[256];

        if (snprintf(path, sizeof path, "%s%s", to, files[i].path + strlen(from)) >= 256) {
            continue;
        }

        if (copy) {
            fake_file_bytes(path, files[i].bytes, files[i].length);
        } else {
            strcpy(files[i].path, path);
        }
    }

    keep_parent(from);

    return true;
}

bool platform_rename(const char *from, const char *to, char error[ERROR_LIMIT]) {
    char real[256];
    follow_folders(from, real);

    if (fake.while_renaming) {
        void (*happens)(void) = fake.while_renaming;
        fake.while_renaming = NULL;
        happens();
    }

    return put(real, to, false, error);
}

bool platform_duplicate(const char *from, const char *to, char error[ERROR_LIMIT]) {
    char real[256];
    follow_folders(from, real);

    return put(real, to, true, error);
}

// Only Git reads the copy, and Git is fake here.
bool platform_copy_file(const char *from, const char *to) {
    return !fake.changes_fail;
}

bool platform_trash(const char *path, char **where, char error[ERROR_LIMIT]) {
    char place[256];
    fake_file("/trash/", "");
    snprintf(place, sizeof place, "/trash/%d", ++fake.trashed);

    if (!platform_rename(path, place, error)) {
        return false;
    }

    *where = strdup(place);

    return true;
}

bool platform_erase(const char *path, char error[ERROR_LIMIT]) {
    char real[256];
    follow_folders(path, real);

    if (fake.changes_fail || platform_stamp(real).file == 0) {
        snprintf(error, ERROR_LIMIT, fake.changes_fail ? "You don’t have permission." : "The file no longer exists.");
        return false;
    }

    for (size_t i = 0; i < FILE_LIMIT; i++) {
        if (files[i].bytes && (same_name(files[i].path, real, sizeof files[i].path) || inside_folder(real, files[i].path))) {
            platform_delete(files[i].path);
        }
    }

    keep_parent(real);

    return true;
}

char *platform_resource(const char *name) {
    char path[64];
    snprintf(path, sizeof path, "/swan/%s", name);

    return strdup(path);
}

char *platform_recovery_new(void) {
    char path[64];
    snprintf(path, sizeof path, "/recovery/%d", ++fake.recoveries);

    return strdup(path);
}

char *platform_recovery_orphan(void) {
    const char *orphan = fake.orphans[0];
    memmove(fake.orphans, fake.orphans + 1, 3 * sizeof *fake.orphans);
    fake.orphans[3] = NULL;

    return orphan ? strdup(orphan) : NULL;
}

void platform_background(void (*work)(void *), void (*done)(void *), void *context) {
    CHECK(job_count < JOB_LIMIT);
    jobs[job_count++] = (Job){work, done, context};
}

void platform_each(void (*work)(void *context, size_t index), void *context, size_t count) {
    for (size_t i = 0; i < count; i++) {
        work(context, i);
    }
}

void platform_after(double seconds, void (*callback)(void *), void *context) {
    CHECK(timer_count < TIMER_LIMIT);
    timers[timer_count++] = (Timer){now + seconds, callback, context};
}

double platform_time(void) {
    return now += fake.look_seconds;
}

PlatformWatch *platform_watch(const char *folder, void (*changed)(void *context, const char *path), void *context) {
    // The workspace, the home folder, and where Git keeps its files.
    PlatformWatch *watch = &watches[in_home(folder) ? 1 : fake.git_folder && strcmp(folder, fake.git_folder) == 0 ? 2 : 0];
    CHECK(!watch->changed);
    *watch = (PlatformWatch){.changed = changed, .context = context};
    snprintf(watch->folder, sizeof watch->folder, "%s", folder);

    if (watch == &watches[0]) {
        snprintf(fake.watched, sizeof fake.watched, "%s", folder);
    }

    return watch;
}

void platform_unwatch(PlatformWatch *watch) {
    if (!watch) {
        return;
    }

    CHECK(watch->changed);
    watch->changed = NULL;

    if (watch == &watches[0]) {
        fake.watched[0] = 0;
    }
}

void fake_change(const char *folder) {
    for (size_t i = 0; i < 3; i++) {
        size_t length = strlen(watches[i].folder);

        if (watches[i].changed && strncmp(folder, watches[i].folder, length) == 0 &&
            (folder[length] == '/' || !folder[length])) {
            watches[i].changed(watches[i].context, folder);
        }
    }
}

void platform_quit(void) {
    fake.quit = !fake.may_quit || fake.may_quit();
}

// A real program would see the real files, and not the fake ones.
bool platform_run(const char *const *arguments) {
    fake.runs++;

    return false;
}

static bool has_argument(const char *const *arguments, const char *wanted) {
    while (*arguments && strcmp(*arguments, wanted) != 0) {
        arguments++;
    }

    return *arguments;
}

static int print(const char *text, char line_end, char **output, size_t *length) {
    *output = strdup(text);
    *length = strlen(text);

    for (char *c = *output; *c; c++) {
        *c = *c == '\n' ? line_end : *c;
    }

    return 0;
}

char *platform_compose(const char *path) {
    return strdup(path);
}

// Every object is the text of the last commit.
static int print_objects(bool texts, const char *input, size_t length, char **output, size_t *output_length) {
    const char *text = fake.committed ? fake.committed : "";
    size_t size = strlen(text);
    size_t count = 0;

    for (size_t i = 0; i < length; i++) {
        count += input[i] == '\n';
    }

    *output = calloc(count * (size + 64) + 1, 1);
    *output_length = 0;

    for (size_t i = 0; i < count; i++) {
        char *end = *output + *output_length;
        *output_length += (size_t)snprintf(end, size + 64, texts ? "object blob %zu\n%s\n" : "object blob %zu\n", size, text);
    }

    return 0;
}

static int print_attributes(const char *const *arguments, const char *paths, size_t length, char **output,
                            size_t *output_length) {
    enum { SIZE = 64 };
    const char *const *names = arguments;
    size_t count = 0;

    while (strcmp(*names++, "--stdin") != 0) {
    }

    while (names[count]) {
        count++;
    }

    *output = calloc(length * count + 1, SIZE);
    *output_length = 0;

    for (const char *path = paths; path < paths + length; path += strlen(path) + 1) {
        for (size_t i = 0; i < count; i++) {
            bool set = fake.endings_converted && strcmp(names[i], "text") == 0;
            *output_length += (size_t)snprintf(*output + *output_length, SIZE, "path%c%s%c%s", 0, names[i], 0,
                                               set ? "set" : "unspecified") + 1;
        }
    }

    return 0;
}

int platform_filter(const char *const *arguments, const char *input, size_t length, char **output,
                    size_t *output_length) {
    while (strchr(arguments[0], '=')) {
        arguments++;
    }

    if (strcmp(arguments[0], "curl") == 0) {
        fake.runs++;
        *output = NULL;
        *output_length = 0;
        return -1;
    }

    CHECK(strcmp(arguments[0], "git") == 0 && !fake.programs_missing);
    fake.filters++;
    now += fake.filter_seconds;

    if (has_argument(arguments, "--absolute-git-dir")) {
        print(fake.git_folder ? fake.git_folder : "", '\n', output, output_length);
        return fake.git_folder ? 0 : 128;
    }

    if (has_argument(arguments, "--batch-check") || has_argument(arguments, "--batch")) {
        return print_objects(has_argument(arguments, "--batch"), input, length, output, output_length);
    }

    if (has_argument(arguments, "diff")) {
        return print(fake.compared ? fake.compared : "", 0, output, output_length);
    }

    if (has_argument(arguments, "ls-files") && has_argument(arguments, "--ignored")) {
        print(fake.ignored ? fake.ignored + strlen("./") : "", '\n', output, output_length);
        *output_length += fake.ignored != NULL;
        return 0;
    }

    if (has_argument(arguments, "ls-files")) {
        return print(fake.fresh ? fake.fresh : "", 0, output, output_length);
    }

    if (has_argument(arguments, "--verify") || has_argument(arguments, "merge-base")) {
        print("commit\n", '\n', output, output_length);
        return fake.main_missing && !has_argument(arguments, "HEAD^{commit}") ? 1 : 0;
    }

    if (has_argument(arguments, "symbolic-ref")) {
        print("", 0, output, output_length);
        return 1;
    }

    if (has_argument(arguments, "check-attr")) {
        return print_attributes(arguments, length > 0 ? input : "", length, output, output_length);
    }

    if (has_argument(arguments, "cat-file")) {
        print(fake.committed ? fake.committed : "", '\n', output, output_length);
        return fake.committed ? 0 : 128;
    }

    if (has_argument(arguments, "--git-path")) {
        return print(".git/objects\n--//\n.git/index\n--//\n\n", '\n', output, output_length);
    }

    if (has_argument(arguments, "status")) {
        return print(fake.status ? fake.status : "", 0, output, output_length);
    }

    if (has_argument(arguments, "config")) {
        print("", 0, output, output_length);
        return 1;
    }

    *output = calloc(length + 1, 1);
    *output_length = 0;

    for (const char *path = input; path < input + length; path += strlen(path) + 1) {
        size_t matched = fake.ignored ? strlen(fake.ignored) : 0;

        if (matched > 0 && strncmp(path, fake.ignored, matched) == 0 && (path[matched] == '/' || !path[matched])) {
            strcpy(*output + *output_length, path);
            *output_length += strlen(path) + 1;
        }
    }

    return *output_length > 0 ? 0 : 1;
}

bool platform_has_program(const char *name) {
    return !fake.programs_missing;
}

void platform_find_programs(void (*found)(void)) {
    if (fake.programs_unknown) {
        fake.found_programs = found;
    } else {
        found();
    }
}

PlatformProcess *platform_start(const char *const *arguments, const char *folder,
                                void (*output)(void *context, const char *bytes, size_t length),
                                void (*ended)(void *context), void *context) {
    if (fake.programs_missing) {
        return NULL;
    }

    CHECK(!program);
    snprintf(fake.program, sizeof fake.program, "%s", arguments[0]);
    snprintf(fake.program_folder, sizeof fake.program_folder, "%s", folder);
    fake.programs_started++;
    program = calloc(1, sizeof *program);
    *program = (PlatformProcess){.output = output, .ended = ended, .context = context};

    return program;
}

void platform_send(PlatformProcess *process, char *bytes, size_t length) {
    CHECK(process && process == program);
    process->received = realloc(process->received, process->length + length + 1);
    memcpy(process->received + process->length, bytes, length);
    process->length += length;
    process->received[process->length] = 0;
    free(bytes);
}

void platform_stop(PlatformProcess *process) {
    CHECK(process && process == program);
    fake.programs_stopped++;
    free(process->received);
    free(process);
    program = NULL;
}

char *fake_program_read(size_t *length) {
    if (!program) {
        return NULL;
    }

    char *received = program->received ? program->received : calloc(1, 1);
    *length = program->length;
    program->received = NULL;
    program->length = 0;

    return received;
}

bool fake_program_write(const char *bytes, size_t length) {
    if (program) {
        // A copy of the exact size, so that reading too far is noticed.
        char *copy = memcpy(malloc(length ? length : 1), bytes, length);
        program->output(program->context, copy, length);
        free(copy);
    }

    return program;
}

bool fake_program_end(void) {
    PlatformProcess *process = program;

    if (process) {
        program = NULL;
        process->ended(process->context);
        free(process->received);
        free(process);
    }

    return process;
}
