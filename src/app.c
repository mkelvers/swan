#include "app.h"

#include "editor/find.h"
#include "editor/keymap.h"
#include "editor/pairs.h"
#include "files/document.h"
#include "files/recovery.h"
#include "server/server.h"
#include "syntax/install.h"
#include "syntax/syntax.h"
#include "text/allocate.h"
#include "text/walk.h"
#include "view/draw.h"
#include "view/popup.h"
#include "view/scroll.h"
#include "view/suggestion_list.h"

#include <string.h>

#define DEFAULT_FONT_SIZE 13.0f
#define BLINK_SECONDS 0.53
#define BLINK_LIMIT 20
#define HOVER_SECONDS 0.4
#define LEAVE_SECONDS 0.3
#define VISIT_LIMIT 100

typedef enum {
    DRAG_NONE,
    DRAG_TEXT,
    DRAG_FIELD,
    DRAG_SCROLLBAR,
} Drag;

typedef struct {
    char *path;
    Position position;
} Visit;

static struct {
    Editor editor;
    Syntax *syntax;
    Server *server;
    char *path;
    FileStamp stamp;
    bool byte_order_mark;
    uint64_t saved_revision;

    View view;
    Frame frame;
    float font_size;
    bool dark;
    bool active;

    bool finding;
    bool find_focused;
    bool find_missing;
    Editor field;
    size_t find_origin;

    Drag drag;
    float drag_x;
    float drag_y;
    float drag_offset;
    int drag_clicks;
    Match drag_origin;
    bool drag_ticking;

    bool suggesting; // Also while the first answer is on its way.
    size_t suggest_start;
    SuggestionList suggestions;

    unsigned blink_generation;
    int blinks;
    bool typing;

    char *popup;
    Match popup_place;
    bool popup_of_mouse;
    size_t popup_top;
    bool popup_leaving;
    double popup_left;
    float rows_scrolled;
    bool describing;
    Match described_word;
    Visit destination;
    Visit visits[VISIT_LIMIT];
    size_t visit_count;
    float mouse_x;
    float mouse_y;
    double mouse_moved;
    bool hover_ticking;

    bool saving;
    bool save_again;
    bool save_again_as;
    bool quit_after_save;

    bool recovery_scheduled;
    bool recovery_running;
    bool recovery_on_disk;
    uint64_t recovered_revision;
    double recovery_seconds;
    char *orphan;

    char *input_text;
} app;

static char *duplicate(const char *text) {
    size_t size = strlen(text) + 1;

    return memcpy(allocate(size), text, size);
}

static bool modified(void) {
    return app.editor.revision != app.saved_revision;
}

static Editor *focused(void) {
    return app.finding && app.find_focused ? &app.field : &app.editor;
}

static const char *display_name(void) {
    const char *slash = app.path ? strrchr(app.path, '/') : NULL;

    if (slash) {
        return slash + 1;
    }

    return app.path ? app.path : "Untitled";
}

static void tell(const char *title, const char *detail) {
    static const char *const buttons[] = {"OK"};
    platform_ask(title, detail, buttons, 1);
}


static bool cursor_visible(void) {
    return app.active && (app.blinks % 2 == 0 || app.blinks >= BLINK_LIMIT);
}

static void blink(void *generation) {
    if ((uintptr_t)generation != app.blink_generation || !app.active || app.blinks >= BLINK_LIMIT) {
        return;
    }

    app.blinks++;
    app.typing &= app.blinks < 2;
    platform_redraw();
    platform_after(BLINK_SECONDS, blink, generation);
}

static void restart_blink(void) {
    app.blinks = 0;
    app.blink_generation++;
    platform_after(BLINK_SECONDS, blink, (void *)(uintptr_t)app.blink_generation);
}


static void schedule_recovery(void);

static void drop_recovery(void) {
    const char *path = platform_recovery_path();

    if (path && app.recovery_on_disk && !app.recovery_running) {
        platform_delete(path);
        app.recovery_on_disk = false;
        app.recovered_revision = 0;
    }
}

static void recovery_done(void *context) {
    RecoveryJob *job = context;
    app.recovery_running = false;
    app.recovery_seconds = job->seconds;

    if (job->succeeded) {
        app.recovery_on_disk = true;
        app.recovered_revision = job->revision;
    }

    // The work recovered from an earlier crash is now safe in this run's file.
    if (job->succeeded && app.orphan) {
        platform_delete(app.orphan);
        free(app.orphan);
        app.orphan = NULL;
    }

    recovery_job_free(job);

    if (!modified()) {
        drop_recovery();
    } else if (app.recovered_revision != app.editor.revision) {
        schedule_recovery();
    }
}

static void write_recovery(void *unused) {
    (void)unused;
    app.recovery_scheduled = false;
    const char *path = platform_recovery_path();
    bool needed = modified() && app.recovered_revision != app.editor.revision;

    if (!path || !needed || app.recovery_running) {
        return;
    }

    app.recovery_running = true;
    RecoveryJob *job = recovery_job_new(path, app.path, app.stamp, app.byte_order_mark, app.editor.buffer,
                                        app.editor.revision);
    platform_background(recovery_job_run, recovery_done, job);
}

static void schedule_recovery(void) {
    if (app.recovery_scheduled || app.recovery_running) {
        return;
    }

    // Large files take a while to write, so they are written less often.
    double delay = app.recovery_seconds * 10;
    app.recovery_scheduled = true;
    platform_after(delay > 1 ? delay : 1, write_recovery, NULL);
}


static bool inside(Box box, float x, float y) {
    return x >= box.x && x < box.x + box.width && y >= box.y && y < box.y + box.height;
}

static bool over_find_bar(float x, float y) {
    return app.finding && inside(find_bar_box(&app.view), x, y);
}

static void close_popup(void) {
    app.describing = false;
    app.popup_leaving = false;

    if (app.popup) {
        free(app.popup);
        app.popup = NULL;
        platform_redraw();
    }
}

static void open_popup(char *text, Match place, bool of_mouse) {
    close_popup();
    app.popup = text;
    app.popup_place = place;
    app.popup_top = 0;
    app.popup_of_mouse = of_mouse;
    platform_redraw();
}

static void close_suggestions(void) {
    if (app.suggesting) {
        app.suggesting = false;
        suggestions_clear(&app.suggestions);
        server_forget_suggestions(app.server);
        platform_redraw();
    }
}

static size_t word_start(size_t offset) {
    const Buffer *buffer = app.editor.buffer;

    while (offset > 0 && walk_is_word(buffer, walk_previous(buffer, offset))) {
        offset = walk_previous(buffer, offset);
    }

    return offset;
}

static void filter_suggestions(void) {
    size_t count;
    bool incomplete;
    const Suggestion *suggestions = server_suggestions(app.server, &count, &incomplete);
    size_t length = app.editor.selections[0].head - app.suggest_start;
    char *typed = allocate(length);
    length = buffer_read(app.editor.buffer, app.suggest_start, length, typed);
    Box word = view_character(&app.view, &app.editor, app.suggest_start);
    suggestions_filter(&app.suggestions, suggestions, count, typed, length, suggestion_rows(&app.view, word));
    free(typed);
    platform_redraw();
}

static void suggestions_arrived(void) {
    if (!app.suggesting) {
        return;
    }

    filter_suggestions();

    if (app.suggestions.count == 0) {
        close_suggestions();
    } else {
        close_popup();
    }
}

static void ask_for_suggestions(char trigger) {
    size_t head = app.editor.selections[0].head;
    app.suggest_start = word_start(head);

    if (server_suggest(app.server, head, trigger, suggestions_arrived)) {
        app.suggesting = true;
    } else {
        close_suggestions();
    }
}

static bool in_code(size_t offset) {
    Kind kind = syntax_kind_at(app.syntax, offset);

    return kind != KIND_COMMENT && kind != KIND_STRING;
}

static void suggest_after_typing(const char *text, size_t length) {
    const Buffer *buffer = app.editor.buffer;
    size_t head = app.editor.selections[0].head;

    if (length == 1 && server_triggers(app.server, *text)) {
        close_suggestions();
        ask_for_suggestions(*text);
        return;
    }

    if (head == 0 || !walk_is_word(buffer, walk_previous(buffer, head))) {
        close_suggestions();
        return;
    }

    char first;
    size_t start = word_start(head);
    bool number = buffer_read(buffer, start, 1, &first) && first >= '0' && first <= '9';
    size_t count;
    bool incomplete;
    server_suggestions(app.server, &count, &incomplete);

    if (app.suggesting && count > 0 && start == app.suggest_start) {
        filter_suggestions();

        if (incomplete || app.suggestions.count == 0) {
            ask_for_suggestions(0);
        }
    } else if (app.suggesting || (!number && in_code(head - 1))) {
        ask_for_suggestions(0);
    }
}

static void suggest_after_deleting(void) {
    if (!app.suggesting) {
        return;
    }

    if (app.editor.selections[0].head > app.suggest_start) {
        suggest_after_typing("", 0);
    } else {
        close_suggestions();
    }
}

static int by_place(const void *a, const void *b) {
    const TextEdit *x = a;
    const TextEdit *y = b;

    return (x->start < y->start) - (x->start > y->start);
}

static const Suggestion *selected_suggestion(void) {
    size_t count;
    bool incomplete;
    const Suggestion *suggestions = server_suggestions(app.server, &count, &incomplete);

    return &suggestions[app.suggestions.shown[app.suggestions.selected]];
}

// Then Enter should start a new line, as if the list weren't there.
static bool already_typed(const Suggestion *suggestion) {
    size_t length = strlen(suggestion->edits[0].text);
    TextEdit edit = server_edit_now(app.server, suggestion->edits[0]);

    if (suggestion->edit_count > 1 || edit.end - edit.start != length) {
        return false;
    }

    char *typed = allocate(length);
    buffer_read(app.editor.buffer, edit.start, length, typed);
    bool same = memcmp(typed, edit.text, length) == 0;
    free(typed);

    return same;
}

static void accept_suggestion(void) {
    Editor *editor = &app.editor;
    const Suggestion *suggestion = selected_suggestion();
    size_t head = editor->selections[0].head;
    TextEdit *edits = allocate(suggestion->edit_count * sizeof *edits);

    for (size_t i = 0; i < suggestion->edit_count; i++) {
        edits[i] = server_edit_now(app.server, suggestion->edits[i]);
    }

    const char *text = edits[0].text;
    size_t length = strlen(text);
    char closing;

    // It can end with the quote that Swan already added.
    if (length > 0 && edits[0].end == head && editor_at_pair_end(editor) &&
        buffer_read(editor->buffer, head, 1, &closing) == 1 && closing == text[length - 1]) {
        edits[0].end++;
    }

    qsort(edits, suggestion->edit_count, sizeof *edits, by_place);
    editor_checkpoint(editor, EDIT_OTHER, head);

    // From the end of the text to its start, so that no edit moves another.
    for (size_t i = 0; i < suggestion->edit_count; i++) {
        size_t size = strlen(edits[i].text);
        editor_change(editor, edits[i].start, edits[i].end, edits[i].text, size);

        if (edits[i].text == text) {
            editor_select(editor, edits[i].start + size, edits[i].start + size);
        }
    }

    free(edits);
    editor_moved(editor);
    close_suggestions();
    scroll_to_cursor(&app.view, editor, REVEAL_NEAREST);
}

static bool suggestions_visible(void) {
    return app.suggesting && app.suggestions.count > 0 && focused() == &app.editor;
}

static Box suggestions_box(void) {
    size_t count;
    bool incomplete;

    return suggestion_box(&app.view, view_character(&app.view, &app.editor, app.suggest_start),
                          server_suggestions(app.server, &count, &incomplete), &app.suggestions);
}

static bool over_suggestions(float x, float y) {
    return suggestions_visible() && inside(suggestions_box(), x, y);
}

// Returns false if the command isn't for the list.
static bool run_in_suggestions(Command command) {
    switch (command) {
    case COMMAND_UP:
        suggestions_move(&app.suggestions, -1);
        return true;
    case COMMAND_DOWN:
        suggestions_move(&app.suggestions, 1);
        return true;
    case COMMAND_PAGE_UP:
        suggestions_move(&app.suggestions, -(long)app.suggestions.rows);
        return true;
    case COMMAND_PAGE_DOWN:
        suggestions_move(&app.suggestions, (long)app.suggestions.rows);
        return true;
    case COMMAND_CANCEL:
        close_suggestions();
        return true;
    case COMMAND_NEWLINE:
    case COMMAND_TAB:
        if (already_typed(selected_suggestion())) {
            return false;
        }

        accept_suggestion();
        return true;
    default:
        return false;
    }
}

static bool touches(const Problem *problem, size_t offset) {
    // One without any text still shows under the character that it is at.
    size_t end = problem->end > problem->start ? problem->end : problem->end + 1;

    return offset >= problem->start && offset < end;
}

// Returns NULL if there are none. The place is where all of them are.
static char *problems_at(size_t offset, Match *place) {
    size_t count;
    const Problem *problems = server_problems(app.server, &count);
    char *text = NULL;
    size_t length = 0;
    *place = (Match){0, SIZE_MAX};

    for (size_t i = 0; i < count && problems[i].start <= offset; i++) {
        if (touches(&problems[i], offset)) {
            size_t size = strlen(problems[i].message) + sizeof "\n\n";
            text = reallocate(text, length + size);
            length += (size_t)snprintf(text + length, size, "%s%s", length ? "\n\n" : "", problems[i].message);
            place->start = problems[i].start;
            place->end = problems[i].end < place->end ? problems[i].end : place->end;
        }
    }

    return text;
}

static Box popup_anchor(void) {
    return view_character(&app.view, &app.editor, app.popup_place.start);
}

static bool over_popup(float x, float y) {
    if (!app.popup) {
        return false;
    }

    // Reaches over the gap to the word.
    size_t limit;
    Box box = popup_box(&app.view, popup_anchor(), app.popup, &limit);

    return inside((Box){box.x, box.y - 3, box.width, box.height + 6}, x, y);
}

static void leave_popup(void *unused) {
    (void)unused;

    // The mouse may have come back, and left again a moment ago.
    if (app.popup_leaving && platform_time() - app.popup_left >= LEAVE_SECONDS - 0.01) {
        close_popup();
    }
}

static long scrolled_rows(float y) {
    app.rows_scrolled += y;
    long rows = (long)(app.rows_scrolled / app.view.font.line_height);
    app.rows_scrolled -= (float)rows * app.view.font.line_height;

    return rows;
}

static void scroll_popup(float y) {
    size_t limit;
    popup_box(&app.view, popup_anchor(), app.popup, &limit);
    long top = (long)app.popup_top + scrolled_rows(y);
    app.popup_top = top < 0 ? 0 : (size_t)top > limit ? limit : (size_t)top;
    platform_redraw();
}

static void open_note(const char *note) {
    size_t head = app.editor.selections[0].head;
    open_popup(duplicate(note), (Match){head, head}, false);
}

static void described(const char *description) {
    if (!app.describing) {
        return;
    }

    if (app.popup_leaving) {
        app.describing = false;
        return;
    }

    bool of_mouse = app.popup_of_mouse;
    Match place;
    char *text = problems_at(app.described_word.start, &place);

    if (description && text) {
        size_t length = strlen(text);
        size_t size = strlen(description) + sizeof "\n\n";
        text = reallocate(text, length + size);
        snprintf(text + length, size, "\n\n%s", description);
    } else if (description) {
        text = duplicate(description);
    }

    if (text) {
        open_popup(text, app.described_word, of_mouse);
    } else if (!of_mouse) {
        open_note("No information found.");
    }

    app.describing = false;
}

// Problems are known already. The rest comes when the server answers.
static void describe(size_t offset, bool of_mouse) {
    Match place;
    char *text = problems_at(offset, &place);
    bool word = walk_is_word(app.editor.buffer, offset);
    close_popup();

    if (text) {
        open_popup(text, place, of_mouse);
    }

    if (word) {
        walk_word(app.editor.buffer, offset, &app.described_word.start, &app.described_word.end);
        app.popup_of_mouse = of_mouse;
        app.describing = server_describe(app.server, offset, described);
    }

    if (!text && !app.describing && !of_mouse) {
        open_note("No information found.");
    }
}

static size_t word_near_cursor(void) {
    const Buffer *buffer = app.editor.buffer;
    size_t head = app.editor.selections[0].head;
    size_t before = head > 0 ? walk_previous(buffer, head) : 0;

    return !walk_is_word(buffer, head) && walk_is_word(buffer, before) ? before : head;
}

static void hover_tick(void *unused) {
    (void)unused;
    double left = app.mouse_moved + HOVER_SECONDS - platform_time();
    app.hover_ticking = left > 0;

    if (left > 0) {
        platform_after(left, hover_tick, NULL);
        return;
    }

    size_t offset;

    if (app.active && !app.popup && !app.describing && !suggestions_visible() && app.drag == DRAG_NONE && !over_find_bar(app.mouse_x, app.mouse_y) &&
        view_character_at(&app.view, &app.editor, app.mouse_x, app.mouse_y, &offset)) {
        describe(offset, true);
    }
}

static void go_to_problem(bool forward) {
    size_t count;
    const Problem *problems = server_problems(app.server, &count);
    size_t head = app.editor.selections[0].head;
    const Problem *found = NULL;

    if (count == 0) {
        return;
    }

    for (size_t i = 0; i < count; i++) {
        const Problem *problem = &problems[forward ? i : count - 1 - i];

        if (forward ? problem->start > head : problem->start < head) {
            found = problem;
            break;
        }
    }

    found = found ? found : &problems[forward ? 0 : count - 1];
    app.find_focused = false;
    editor_select(&app.editor, found->start, found->start);
    scroll_to_cursor(&app.view, &app.editor, REVEAL_CENTER);
    Match place;
    char *text = problems_at(found->start, &place);
    open_popup(text, place, false);
}

static void refresh(uint64_t revision_before) {
    if (app.editor.revision != revision_before) {
        app.typing = true;
        syntax_update(app.syntax, app.editor.buffer);
        server_update(app.server, app.editor.buffer);
        platform_title(app.path, modified());
        app.find_missing = false;
        app.find_origin = selection_start(&app.editor.selections[0]);

        if (modified()) {
            schedule_recovery();
        } else {
            drop_recovery();
        }
    }

    restart_blink();
    platform_redraw();
}

static void open_syntax(void) {
    syntax_close(app.syntax);
    app.syntax = syntax_open(app.path, app.editor.buffer);
}

static void open_language(void) {
    open_syntax();
    app.server = server_open(app.server, app.path, app.editor.buffer);
}

static void language_installed(void) {
    if (!app.syntax) {
        open_syntax();
        platform_redraw();
    }
}

static void set_document(char *bytes, size_t length, char *path, FileStamp stamp, bool byte_order_mark) {
    close_suggestions();
    editor_close(&app.editor);
    editor_open(&app.editor, bytes, length);
    free(app.path);
    app.path = path;
    open_language();
    app.stamp = stamp;
    app.byte_order_mark = byte_order_mark;
    app.saved_revision = app.editor.revision;
    app.view.scroll_x = 0;
    app.view.scroll_y = 0;
    app.view.widest = 0;
    close_popup();
    app.typing = false;
    app.find_missing = false;
    app.find_origin = 0;
    platform_title(app.path, false);
    restart_blink();
    platform_redraw();
}


static void save(bool choose_path);

static void save_done(void *context) {
    SaveJob *job = context;
    app.saving = false;

    if (job->succeeded) {
        app.saved_revision = job->revision;
        app.stamp = job->stamp;
        server_saved(app.server);
        platform_title(app.path, modified());

        if (!modified()) {
            drop_recovery();
        }
    } else {
        char title[ERROR_LIMIT];
        snprintf(title, sizeof title, "Couldn’t save “%s”", display_name());
        tell(title, job->error);
        app.quit_after_save = false;
        app.save_again = false;
        app.save_again_as = false;
    }

    save_job_free(job);

    if (app.save_again) {
        bool choose_path = app.save_again_as;
        app.save_again = false;
        app.save_again_as = false;
        save(choose_path);
    } else if (app.quit_after_save) {
        app.quit_after_save = false;
        platform_quit();
    }
}

static bool same_stamp(FileStamp a, FileStamp b) {
    return a.file == b.file && a.size == b.size && a.modified == b.modified;
}

static bool exists(FileStamp stamp) {
    return stamp.file != 0;
}

static void save(bool choose_path) {
    if (app.saving) {
        app.save_again = true;
        app.save_again_as |= choose_path;
        return;
    }

    if (!app.path || choose_path) {
        char *path = platform_choose_save(app.path ? display_name() : "Untitled.txt");

        if (!path) {
            app.quit_after_save = false;
            return;
        }

        // The save panel has already asked about replacing an existing file.
        free(app.path);
        app.path = path;
        open_language();
        app.stamp = platform_stamp(path);
    }

    FileStamp now = platform_stamp(app.path);

    if (exists(now) && !same_stamp(now, app.stamp)) {
        static const char *const buttons[] = {"Overwrite", "Cancel"};
        char title[ERROR_LIMIT];
        snprintf(title, sizeof title, "“%s” changed on disk", display_name());

        if (platform_ask(title, "Another program changed it. Saving replaces those changes.", buttons, 2) != 0) {
            app.quit_after_save = false;
            return;
        }
    }

    app.saving = true;
    SaveJob *job = save_job_new(app.path, app.editor.buffer, app.byte_order_mark, app.editor.revision);
    platform_background(save_job_run, save_done, job);
}

static bool may_discard(bool quitting) {
    // While a save runs the text on disk isn't final, so wait for it.
    if (app.saving) {
        app.quit_after_save = quitting;
        return false;
    }

    if (!modified()) {
        return true;
    }

    static const char *const buttons[] = {"Save", "Don’t Save", "Cancel"};
    char title[ERROR_LIMIT];
    snprintf(title, sizeof title, "Save changes to “%s”?", display_name());
    int answer = platform_ask(title, "Your changes will be lost if you don’t save them.", buttons, 3);

    if (answer == 0) {
        app.quit_after_save = quitting;
        save(false);
        return false;
    }

    if (answer != 1) {
        return false;
    }

    app.saved_revision = app.editor.revision;
    drop_recovery();

    return true;
}

bool app_may_close(void) {
    return may_discard(true);
}

void app_open(const char *path) {
    if (!may_discard(false)) {
        return;
    }

    // A path that doesn't exist yet becomes a new document that saves there.
    LoadedFile file = {0};
    char error[ERROR_LIMIT];

    if (exists(platform_stamp(path)) && !document_load(path, &file, error)) {
        char title[ERROR_LIMIT];
        const char *slash = strrchr(path, '/');
        snprintf(title, sizeof title, "Couldn’t open “%.150s”", slash ? slash + 1 : path);
        tell(title, error);
        return;
    }

    set_document(file.bytes, file.length, duplicate(path), file.stamp, file.byte_order_mark);
}

static bool go_to_visit(Visit visit) {
    if (!app.path || strcmp(app.path, visit.path) != 0) {
        app_open(visit.path);
    }

    if (!app.path || strcmp(app.path, visit.path) != 0) {
        return false;
    }

    size_t offset = position_offset(app.editor.buffer, visit.position);
    app.find_focused = false;
    editor_select(&app.editor, offset, offset);
    scroll_to_cursor(&app.view, &app.editor, REVEAL_CENTER);
    refresh(app.editor.revision);

    return true;
}

static void go_to_definition(void *unused) {
    (void)unused;
    Visit destination = app.destination;
    app.destination = (Visit){0};

    if (!destination.path || !app.path) {
        free(destination.path);
        return;
    }

    Visit here = {duplicate(app.path), position_at(app.editor.buffer, app.editor.selections[0].head)};

    if (go_to_visit(destination)) {
        if (app.visit_count == VISIT_LIMIT) {
            free(app.visits[0].path);
            memmove(app.visits, app.visits + 1, --app.visit_count * sizeof *app.visits);
        }

        app.visits[app.visit_count++] = here;
    } else {
        free(here.path);
    }

    free(destination.path);
}

static void defined(const char *path, Position position) {
    if (!path) {
        open_note("No definition found.");
        return;
    }

    // Opening another file may close the server, which is still busy with this answer.
    free(app.destination.path);
    app.destination = (Visit){duplicate(path), position};
    platform_after(0, go_to_definition, NULL);
}

static void define(size_t offset) {
    if (!server_define(app.server, offset, defined)) {
        open_note("No definition found.");
    }
}

static void go_back(void) {
    if (app.visit_count > 0 && go_to_visit(app.visits[app.visit_count - 1])) {
        free(app.visits[--app.visit_count].path);
    }
}

static void new_document(void) {
    if (may_discard(false)) {
        set_document(NULL, 0, NULL, (FileStamp){0}, false);
    }
}

static void reload_if_changed(void) {
    if (!app.path || app.saving || modified()) {
        return;
    }

    FileStamp now = platform_stamp(app.path);
    LoadedFile file;
    char error[ERROR_LIMIT];

    if (!exists(now) || same_stamp(now, app.stamp) || !document_load(app.path, &file, error)) {
        return;
    }

    double scroll_y = app.view.scroll_y;
    size_t line = buffer_line_at(app.editor.buffer, app.editor.selections[0].head);
    set_document(file.bytes, file.length, duplicate(app.path), file.stamp, file.byte_order_mark);
    size_t last = buffer_line_count(app.editor.buffer) - 1;
    size_t head = buffer_line_start(app.editor.buffer, line < last ? line : last);
    editor_select(&app.editor, head, head);
    scroll_by(&app.view, &app.editor, 0, scroll_y);
}


static void close_find(void) {
    app.finding = false;
    app.find_focused = false;
    editor_compose(&app.field, "", 0, 0);
    platform_redraw();
}

static char *query_text(size_t *length) {
    *length = buffer_length(app.field.buffer);
    char *query = allocate(*length);
    buffer_read(app.field.buffer, 0, *length, query);

    return query;
}

static void go_to_match(Match match) {
    editor_select(&app.editor, match.start, match.end);
    scroll_to_cursor(&app.view, &app.editor, REVEAL_CENTER);
}

static void find(bool forward, size_t from) {
    size_t length;
    char *query = query_text(&length);
    const Buffer *buffer = app.editor.buffer;
    size_t end = buffer_length(buffer);
    Match match;
    bool found;

    if (forward) {
        found = find_first(buffer, query, length, from, end, &match) ||
                find_first(buffer, query, length, 0, from, &match);
    } else {
        found = find_last(buffer, query, length, 0, from, &match) ||
                find_last(buffer, query, length, from, end, &match);
    }

    app.find_missing = !found && length > 0;

    if (found) {
        go_to_match(match);
    }

    free(query);
}

static void update_find(bool jump) {
    if (!jump) {
        return;
    }

    if (buffer_length(app.field.buffer) == 0) {
        app.find_missing = false;
        editor_select(&app.editor, app.find_origin, app.find_origin);
        return;
    }

    find(true, app.find_origin);
}

static void open_find(void) {
    const Selection *selection = &app.editor.selections[0];
    size_t start = selection_start(selection);
    size_t length = selection_end(selection) - start;
    bool one_line = buffer_line_at(app.editor.buffer, start) == buffer_line_at(app.editor.buffer, start + length);
    app.finding = true;
    app.find_focused = true;
    app.find_origin = start;
    app.find_missing = false;
    editor_run(&app.field, COMMAND_SELECT_ALL, false, 1);

    if (length > 0 && length < 1000 && one_line) {
        char *text = allocate(length);
        buffer_read(app.editor.buffer, start, length, text);
        editor_insert(&app.field, text, length, EDIT_OTHER);
        editor_run(&app.field, COMMAND_SELECT_ALL, false, 1);
        free(text);
    }
}

static void find_again(bool forward) {
    const Selection *selection = &app.editor.selections[0];

    if (buffer_length(app.field.buffer) == 0) {
        open_find();
        return;
    }

    find(forward, forward ? selection_end(selection) : selection_start(selection));
    app.find_origin = selection_start(&app.editor.selections[0]);
}


static void set_font_size(float size) {
    size = size < 8 ? 8 : size > 40 ? 40 : size;
    double line = app.view.scroll_y / (double)app.view.font.line_height;
    app.font_size = size;
    app.view.font = platform_font(size, app.view.scale);
    app.view.scroll_y = line * (double)app.view.font.line_height;
}

static bool run_app_command(Command command) {
    switch (command) {
    case COMMAND_SUGGEST:
        app.find_focused = false;
        ask_for_suggestions(0);
        return true;
    case COMMAND_DESCRIBE:
        app.find_focused = false;
        describe(word_near_cursor(), false);
        return true;
    case COMMAND_DEFINE:
        app.find_focused = false;
        define(word_near_cursor());
        return true;
    case COMMAND_GO_BACK:
        go_back();
        return true;
    case COMMAND_NEXT_PROBLEM:
        go_to_problem(true);
        return true;
    case COMMAND_PREVIOUS_PROBLEM:
        go_to_problem(false);
        return true;
    case COMMAND_NEW:
        new_document();
        return true;
    case COMMAND_OPEN: {
        char *path = platform_choose_open();

        if (path) {
            app_open(path);
        }

        free(path);
        return true;
    }
    case COMMAND_SAVE:
        save(false);
        return true;
    case COMMAND_SAVE_AS:
        save(true);
        return true;
    case COMMAND_FIND:
        open_find();
        return true;
    case COMMAND_FIND_NEXT:
        find_again(true);
        return true;
    case COMMAND_FIND_PREVIOUS:
        find_again(false);
        return true;
    case COMMAND_CANCEL:
        if (app.finding) {
            close_find();
        } else {
            size_t head = app.editor.selections[0].head;
            editor_select(&app.editor, head, head);
        }
        return true;
    case COMMAND_ZOOM_IN:
        set_font_size(app.font_size + 1);
        return true;
    case COMMAND_ZOOM_OUT:
        set_font_size(app.font_size - 1);
        return true;
    case COMMAND_ZOOM_RESET:
        set_font_size(DEFAULT_FONT_SIZE);
        return true;
    default:
        return false;
    }
}

static void run(Command command, bool extend) {
    uint64_t before = app.editor.revision;
    bool popup = app.popup;
    close_popup();

    if (popup && command == COMMAND_CANCEL) {
        return;
    }

    if (suggestions_visible() && !extend && run_in_suggestions(command)) {
        refresh(before);
        return;
    }

    if (command != COMMAND_DELETE_LEFT) {
        close_suggestions();
    }

    if (run_app_command(command)) {
        refresh(before);
        return;
    }

    Editor *editor = focused();
    uint64_t field_before = app.field.revision;
    editor_run(editor, command, extend, view_page(&app.view));

    if (editor == &app.field) {
        update_find(app.field.revision != field_before);
    } else if (command != COMMAND_SELECT_ALL && command != COMMAND_COPY) {
        scroll_to_cursor(&app.view, &app.editor, REVEAL_NEAREST);
    }

    refresh(before);

    if (command == COMMAND_DELETE_LEFT) {
        suggest_after_deleting();
    }
}

void app_command(Command command) {
    run(command, false);
}

bool app_key(uint32_t key, unsigned modifiers) {
    bool in_field = focused() == &app.field;

    if (in_field && key == KEY_ENTER) {
        run(modifiers & MODIFIER_SHIFT ? COMMAND_FIND_PREVIOUS : COMMAND_FIND_NEXT, false);
        return true;
    }

    if (in_field && key == KEY_TAB) {
        app.find_focused = false;
        refresh(app.editor.revision);
        return true;
    }

    bool extend;
    Command command = keymap_command(key, modifiers, &extend);

    if (command == COMMAND_NONE) {
        return false;
    }

    run(command, extend);

    return true;
}

void app_text(const char *text, size_t length, size_t start, size_t end) {
    Editor *editor = focused();
    uint64_t before = app.editor.revision;
    uint64_t field_before = app.field.revision;
    bool composed = editor->composition.length > 0;
    close_popup();
    editor_compose(editor, "", 0, 0);

    if (start != NO_REPLACEMENT) {
        editor_select(editor, start, end);
        editor_insert(editor, text, length, EDIT_OTHER);
    } else if (composed || editor == &app.field) {
        editor_insert(editor, text, length, EDIT_TYPE);
    } else {
        bool opens = length == 1 && pairs_closing(text[0]);
        bool may_add = !opens || syntax_may_pair(app.syntax, editor->selections[0].head, text[0]);
        pairs_type(editor, text, length, may_add);
    }

    if (editor == &app.field) {
        update_find(app.field.revision != field_before);
    } else {
        scroll_to_cursor(&app.view, &app.editor, REVEAL_NEAREST);
    }

    refresh(before);

    if (editor == &app.field || start != NO_REPLACEMENT) {
        close_suggestions();
    } else {
        suggest_after_typing(text, length);
    }
}

void app_compose(const char *text, size_t length, size_t cursor) {
    uint64_t before = app.editor.revision;
    close_popup();
    close_suggestions();
    editor_compose(focused(), text, length, cursor);

    if (focused() == &app.editor) {
        scroll_to_cursor(&app.view, &app.editor, REVEAL_NEAREST);
    }

    refresh(before);
}

InputContext app_input_context(void) {
    enum { BEFORE = 512, LIMIT = 4096 };
    const Editor *editor = focused();
    const Buffer *buffer = editor->buffer;
    size_t start = selection_start(&editor->selections[0]);
    size_t end = selection_end(&editor->selections[0]);
    size_t line_start = buffer_line_start(buffer, buffer_line_at(buffer, start));
    size_t base = line_start;

    if (start - line_start > BEFORE) {
        size_t column = walk_previous(buffer, start - BEFORE);
        base = column > line_start ? column : line_start;
    }

    free(app.input_text);
    app.input_text = allocate(LIMIT);
    size_t length = buffer_read(buffer, base, LIMIT, app.input_text);
    size_t selected = end - base < length ? end - base : length;

    return (InputContext){app.input_text, length, start - base, selected, base, &editor->composition};
}

Box app_cursor_box(void) {
    if (focused() == &app.editor) {
        return view_cursor(&app.view, &app.editor);
    }

    Box box = find_bar_box(&app.view);
    View inner = find_bar_view(&app.view, &app.field);
    Box cursor = view_cursor(&inner, &app.field);
    cursor.x += box.x + 12 - view_text_left(&inner, &app.field);
    cursor.y = box.y + 8;

    return cursor;
}


static size_t field_offset(float x) {
    Box box = find_bar_box(&app.view);
    View inner = find_bar_view(&app.view, &app.field);
    float left = x - box.x - 12 + view_text_left(&inner, &app.field);

    return view_offset_at(&inner, &app.field, left, VIEW_TOP + 1);
}

bool app_over_text(float x, float y) {
    if (over_popup(x, y) || over_suggestions(x, y)) {
        return false;
    }

    return over_find_bar(x, y) || x < app.view.width - SCROLLBAR_WIDTH;
}

static Match unit_at(size_t offset, int clicks) {
    const Buffer *buffer = app.editor.buffer;
    Match unit = {offset, offset};

    if (clicks == 2) {
        walk_word(buffer, offset, &unit.start, &unit.end);
    } else if (clicks >= 3) {
        size_t line = buffer_line_at(buffer, offset);
        unit.start = buffer_line_start(buffer, line);
        unit.end = line + 1 < buffer_line_count(buffer) ? buffer_line_start(buffer, line + 1) : buffer_length(buffer);
    }

    return unit;
}

static void drag_text(void) {
    Match unit = unit_at(view_offset_at(&app.view, &app.editor, app.drag_x, app.drag_y), app.drag_clicks);

    if (unit.start < app.drag_origin.start) {
        editor_select(&app.editor, app.drag_origin.end, unit.start);
    } else {
        editor_select(&app.editor, app.drag_origin.start, unit.end);
    }
}

static void drag_tick(void *unused) {
    (void)unused;
    app.drag_ticking = false;
    float over = app.drag_y < 0 ? app.drag_y : app.drag_y > app.view.height ? app.drag_y - app.view.height : 0;

    if (app.drag != DRAG_TEXT || over == 0) {
        return;
    }

    scroll_by(&app.view, &app.editor, 0, (double)over * 0.3);
    drag_text();
    platform_redraw();
    app.drag_ticking = true;
    platform_after(1.0 / 60, drag_tick, NULL);
}

void app_mouse_down(float x, float y, int clicks, bool extend) {
    if (over_popup(x, y)) {
        return;
    }

    close_popup();

    if (over_suggestions(x, y)) {
        uint64_t before = app.editor.revision;
        app.suggestions.selected = suggestion_at(&app.view, suggestions_box(), &app.suggestions, y);
        accept_suggestion();
        refresh(before);
        return;
    }

    close_suggestions();
    app.drag_x = x;
    app.drag_y = y;

    if (over_find_bar(x, y)) {
        size_t offset = field_offset(x);
        app.find_focused = true;
        app.drag = DRAG_FIELD;
        editor_select(&app.field, extend ? app.field.selections[0].anchor : offset, offset);

        if (clicks >= 2) {
            editor_run(&app.field, COMMAND_SELECT_ALL, false, 1);
        }

        refresh(app.editor.revision);
        return;
    }

    Box handle = scroll_handle(&app.view, &app.editor);

    if (handle.height > 0 && x >= handle.x) {
        app.drag = DRAG_SCROLLBAR;
        app.drag_offset = inside(handle, x, y) ? y - handle.y : handle.height / 2;
        app_mouse_drag(x, y);
        return;
    }

    app.find_focused = false;
    app.drag = DRAG_TEXT;
    app.drag_clicks = clicks;
    app.drag_origin = unit_at(view_offset_at(&app.view, &app.editor, x, y), clicks);

    if (extend) {
        size_t anchor = app.editor.selections[0].anchor;
        app.drag_origin = (Match){anchor, anchor};
        drag_text();
    } else {
        editor_select(&app.editor, app.drag_origin.start, app.drag_origin.end);
    }

    refresh(app.editor.revision);
}

void app_follow(float x, float y) {
    size_t offset;

    if (over_popup(x, y) || over_find_bar(x, y) || over_suggestions(x, y) ||
        !view_character_at(&app.view, &app.editor, x, y, &offset)) {
        app_mouse_down(x, y, 1, false);
        return;
    }

    close_popup();
    close_suggestions();
    app.find_focused = false;
    editor_select(&app.editor, offset, offset);
    refresh(app.editor.revision);
    define(offset);
}

void app_mouse_drag(float x, float y) {
    app.drag_x = x;
    app.drag_y = y;

    switch (app.drag) {
    case DRAG_NONE:
        return;
    case DRAG_SCROLLBAR:
        scroll_drag(&app.view, &app.editor, y - app.drag_offset);
        break;
    case DRAG_FIELD:
        editor_select(&app.field, app.field.selections[0].anchor, field_offset(x));
        break;
    case DRAG_TEXT:
        drag_text();

        if (!app.drag_ticking && (y < 0 || y > app.view.height)) {
            app.drag_ticking = true;
            platform_after(1.0 / 60, drag_tick, NULL);
        }
        break;
    }

    refresh(app.editor.revision);
}

void app_mouse_up(void) {
    app.drag = DRAG_NONE;
}

void app_mouse_move(float x, float y) {
    app.mouse_x = x;
    app.mouse_y = y;
    app.mouse_moved = platform_time();

    if ((app.popup || app.describing) && app.popup_of_mouse) {
        size_t offset;
        Match place = app.popup ? app.popup_place : app.described_word;
        bool over = view_character_at(&app.view, &app.editor, x, y, &offset) && offset >= place.start &&
                    offset < place.end;

        if (over || over_popup(x, y)) {
            app.popup_leaving = false;
        } else if (!app.popup) {
            close_popup();
        } else if (!app.popup_leaving) {
            app.popup_leaving = true;
            app.popup_left = app.mouse_moved;
            platform_after(LEAVE_SECONDS, leave_popup, NULL);
        }
    }

    if (!app.hover_ticking) {
        app.hover_ticking = true;
        platform_after(HOVER_SECONDS, hover_tick, NULL);
    }
}

void app_scroll(float x, float y) {
    if (over_popup(app.mouse_x, app.mouse_y)) {
        scroll_popup(y);
        return;
    }

    close_popup();

    if (over_suggestions(app.mouse_x, app.mouse_y)) {
        suggestions_scroll(&app.suggestions, scrolled_rows(y));
        platform_redraw();
        return;
    }

    close_suggestions();
    scroll_by(&app.view, &app.editor, (double)x, (double)y);
    platform_redraw();
}


void app_resize(float width, float height, float scale) {
    bool scale_changed = scale != app.view.scale;

    if (scale_changed || width != app.view.width || height != app.view.height) {
        close_suggestions();
    }

    app.view.width = width;
    app.view.height = height;
    app.view.scale = scale;

    if (scale_changed) {
        app.view.font = platform_font(app.font_size, scale);
    }

    scroll_by(&app.view, &app.editor, 0, 0);
    platform_redraw();
}

void app_set_dark(bool dark) {
    app.dark = dark;
    platform_redraw();
}

void app_set_active(bool active) {
    app.active = active;
    close_popup();
    close_suggestions();

    if (active) {
        reload_if_changed();
    }

    restart_blink();
    platform_redraw();
}

const Frame *app_draw(void) {
    const Theme *theme = theme_for(app.dark);
    size_t length = 0;
    char *query = app.finding ? query_text(&length) : NULL;
    bool in_field = focused() == &app.field;
    frame_begin(&app.frame, theme->background);
    size_t problem_count;
    const Problem *problems = server_problems(app.server, &problem_count);
    draw_editor(&app.frame, &app.view, &app.editor, theme,
                (DrawOptions){app.syntax, query, length, cursor_visible() && !in_field, problems, problem_count,
                              !app.typing && !app.popup && !suggestions_visible()});

    if (app.popup) {
        draw_popup(&app.frame, &app.view, theme, popup_anchor(), app.popup, app.popup_top);
    }

    if (app.finding) {
        draw_find_bar(&app.frame, &app.view, &app.field, theme,
                      (FindBarState){in_field, cursor_visible(), app.find_missing});
    }

    if (suggestions_visible()) {
        bool incomplete;
        const Suggestion *suggestions = server_suggestions(app.server, &length, &incomplete);
        draw_suggestions(&app.frame, &app.view, theme, suggestions_box(), suggestions, &app.suggestions);
    }

    free(query);

    return &app.frame;
}

static bool restore_orphan(void) {
    char *orphan = platform_recovery_orphan();
    Recovered recovered;

    if (!orphan) {
        return false;
    }

    if (!recovery_load(orphan, &recovered)) {
        free(orphan);
        return false;
    }

    static const char *const buttons[] = {"Restore", "Not Now", "Delete"};
    const char *slash = recovered.path ? strrchr(recovered.path, '/') : NULL;
    const char *name = slash ? slash + 1 : "Untitled";
    char title[ERROR_LIMIT];
    snprintf(title, sizeof title, "Restore unsaved changes to “%.150s”?", name);
    int answer = platform_ask(title, "Swan closed before they were saved.", buttons, 3);

    if (answer != 0) {
        if (answer == 2) {
            platform_delete(orphan);
        }

        free(recovered.path);
        free(recovered.bytes);
        free(orphan);
        return false;
    }

    set_document(recovered.bytes, recovered.length, recovered.path, recovered.stamp, recovered.byte_order_mark);
    app.saved_revision = 0;
    app.orphan = orphan;
    platform_title(app.path, true);
    schedule_recovery();

    return true;
}

void app_start(const char *path) {
    app.active = true;
    app.font_size = DEFAULT_FONT_SIZE;
    app.view = (View){.width = 800, .height = 600, .scale = 2, .font = platform_font(DEFAULT_FONT_SIZE, 2)};
    editor_open(&app.field, NULL, 0);
    app.field.single_line = true;
    set_document(NULL, 0, NULL, (FileStamp){0}, false);

    if (!restore_orphan() && path) {
        app_open(path);
    }

    install_languages(language_installed);
}

void app_stop(void) {
    close_suggestions();
    syntax_close(app.syntax);
    server_close(app.server);
    editor_close(&app.editor);
    editor_close(&app.field);
    frame_free(&app.frame);
    free(app.path);
    free(app.orphan);
    free(app.input_text);
    free(app.popup);
    free(app.destination.path);

    while (app.visit_count > 0) {
        free(app.visits[--app.visit_count].path);
    }

    unsigned generation = app.blink_generation + 1;
    memset(&app, 0, sizeof app);
    app.blink_generation = generation;
}
