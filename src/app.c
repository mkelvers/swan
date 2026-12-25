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
#include "view/preview.h"
#include "view/scroll.h"
#include "view/suggestion_list.h"

#include <math.h>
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

typedef struct {
    Editor editor;
    Syntax *syntax;
    char *path;
    FileStamp stamp;
    View view;
    float x;
    float y;
} Side;

// A name that was followed, or its definition.
typedef struct {
    const Side *side;
    Match place;
} Mark;

enum { MARK_LIMIT = 2 };

static struct {
    Side left;
    Side right; // Only to read. It has a path while it is open.
    Side preview; // Over the others. It has a path while it is open.
    Side *side; // The one that the keyboard goes to.
    float width;
    float height;

    Server *server;
    bool byte_order_mark;
    uint64_t saved_revision;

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
    Side *popup_side; // Also while the server is asked for one.
    Match popup_place;
    bool popup_of_mouse;
    size_t popup_top;
    bool popup_leaving;
    double popup_left;
    float rows_scrolled;
    bool describing;
    Match described_word;
    Side *define_side;
    size_t define_offset;
    Mark marks[MARK_LIMIT];
    size_t mark_count;
    size_t define_from; // Where going back returns to.
    Visit visits[VISIT_LIMIT];
    size_t visit_count;
    float mouse_x;
    float mouse_y;
    double mouse_moved;
    bool hover_ticking;
    bool clicked; // Until the mouse has left the place.
    float clicked_x;
    float clicked_y;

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
    return app.left.editor.revision != app.saved_revision;
}

static Editor *focused(void) {
    return app.finding && app.find_focused ? &app.field : &app.side->editor;
}

static const char *name_of(const char *path) {
    const char *slash = strrchr(path, '/');

    return slash ? slash + 1 : path;
}

static const char *display_name(void) {
    return app.left.path ? name_of(app.left.path) : "Untitled";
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
    } else if (app.recovered_revision != app.left.editor.revision) {
        schedule_recovery();
    }
}

static void write_recovery(void *unused) {
    (void)unused;
    app.recovery_scheduled = false;
    const char *path = platform_recovery_path();
    bool needed = modified() && app.recovered_revision != app.left.editor.revision;

    if (!path || !needed || app.recovery_running) {
        return;
    }

    app.recovery_running = true;
    RecoveryJob *job = recovery_job_new(path, app.left.path, app.left.stamp, app.byte_order_mark, app.left.editor.buffer,
                                        app.left.editor.revision);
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

static Side *side_at(float x) {
    return app.right.path && x >= app.right.x ? &app.right : &app.left;
}

static bool over_find_bar(float x, float y) {
    return app.finding && inside(find_bar_box(&app.side->view), x - app.side->x, y - app.side->y);
}

static bool character_at(const Side *side, float x, float y, size_t *offset) {
    return y >= side->y && view_character_at(&side->view, &side->editor, x - side->x, y - side->y, offset);
}

static void clear_marks(void) {
    if (app.mark_count > 0) {
        app.mark_count = 0;
        platform_redraw();
    }
}

static void mark_word(const Side *side, size_t offset) {
    Mark mark = {.side = side};

    if (walk_is_word(side->editor.buffer, offset)) {
        walk_word(side->editor.buffer, offset, &mark.place.start, &mark.place.end);
        app.marks[app.mark_count++] = mark;
    }
}

static void unload(Side *side) {
    clear_marks();
    syntax_close(side->syntax);
    side->syntax = NULL;
    free(side->path);
    side->path = NULL;
    editor_close(&side->editor);
    editor_open(&side->editor, NULL, 0);
}

static void close_preview(void) {
    if (app.preview.path) {
        unload(&app.preview);
        platform_redraw();
    }
}

static Box preview_place(void) {
    const Side *preview = &app.preview;
    float header = source_header_height(&preview->view);

    return (Box){preview->x, preview->y - header, preview->view.width, preview->view.height + header};
}

static bool over_preview(float x, float y) {
    return app.preview.path && inside(preview_place(), x, y);
}

static void close_popup(void) {
    close_preview();
    app.describing = false;
    app.popup_leaving = false;

    if (app.popup) {
        free(app.popup);
        app.popup = NULL;
        platform_redraw();
    }
}

static void open_popup(Side *side, char *text, Match place, bool of_mouse) {
    close_popup();
    app.popup_side = side;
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
    const Buffer *buffer = app.left.editor.buffer;

    while (offset > 0 && walk_is_word(buffer, walk_previous(buffer, offset))) {
        offset = walk_previous(buffer, offset);
    }

    return offset;
}

static void filter_suggestions(void) {
    size_t count;
    bool incomplete;
    const Suggestion *suggestions = server_suggestions(app.server, &count, &incomplete);
    size_t length = app.left.editor.selections[0].head - app.suggest_start;
    char *typed = allocate(length);
    length = buffer_read(app.left.editor.buffer, app.suggest_start, length, typed);
    Box word = view_character(&app.left.view, &app.left.editor, app.suggest_start);
    suggestions_filter(&app.suggestions, suggestions, count, typed, length, suggestion_rows(&app.left.view, word));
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
    size_t head = app.left.editor.selections[0].head;
    app.suggest_start = word_start(head);

    if (server_suggest(app.server, head, trigger, suggestions_arrived)) {
        app.suggesting = true;
    } else {
        close_suggestions();
    }
}

static bool in_code(size_t offset) {
    Kind kind = syntax_kind_at(app.left.syntax, offset);

    return kind != KIND_COMMENT && kind != KIND_STRING;
}

static void suggest_after_typing(const char *text, size_t length) {
    const Buffer *buffer = app.left.editor.buffer;
    size_t head = app.left.editor.selections[0].head;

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

    if (app.left.editor.selections[0].head > app.suggest_start) {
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
    buffer_read(app.left.editor.buffer, edit.start, length, typed);
    bool same = memcmp(typed, edit.text, length) == 0;
    free(typed);

    return same;
}

static void accept_suggestion(void) {
    Editor *editor = &app.left.editor;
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
    scroll_to_cursor(&app.left.view, editor, REVEAL_NEAREST);
}

static bool suggestions_visible(void) {
    return app.suggesting && app.suggestions.count > 0 && focused() == &app.left.editor;
}

static Box suggestions_box(void) {
    size_t count;
    bool incomplete;

    return suggestion_box(&app.left.view, view_character(&app.left.view, &app.left.editor, app.suggest_start),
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
static char *problems_at(const Side *side, size_t offset, Match *place) {
    size_t count;
    const Problem *problems = server_problems(app.server, side->path, &count);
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
    return view_character(&app.popup_side->view, &app.popup_side->editor, app.popup_place.start);
}

static bool over_popup(float x, float y) {
    if (!app.popup) {
        return false;
    }

    // Reaches over the gap to the word.
    size_t limit;
    Box box = popup_box(&app.popup_side->view, popup_anchor(), app.popup, &limit);

    return inside((Box){box.x, box.y - 3, box.width, box.height + 6}, x - app.popup_side->x,
                  y - app.popup_side->y);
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
    long rows = (long)(app.rows_scrolled / app.left.view.font.line_height);
    app.rows_scrolled -= (float)rows * app.left.view.font.line_height;

    return rows;
}

static void scroll_popup(float y) {
    size_t limit;
    popup_box(&app.popup_side->view, popup_anchor(), app.popup, &limit);
    long top = (long)app.popup_top + scrolled_rows(y);
    app.popup_top = top < 0 ? 0 : (size_t)top > limit ? limit : (size_t)top;
    platform_redraw();
}

static void open_note_at(Side *side, size_t offset, const char *note) {
    open_popup(side, duplicate(note), (Match){offset, offset}, false);
}

static void open_note(const char *note) {
    open_note_at(app.side, app.side->editor.selections[0].head, note);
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
    char *text = problems_at(app.popup_side, app.described_word.start, &place);

    if (description && text) {
        size_t length = strlen(text);
        size_t size = strlen(description) + sizeof "\n\n";
        text = reallocate(text, length + size);
        snprintf(text + length, size, "\n\n%s", description);
    } else if (description) {
        text = duplicate(description);
    }

    if (text) {
        open_popup(app.popup_side, text, app.described_word, of_mouse);
    } else if (!of_mouse) {
        open_note("No information found.");
    }

    app.describing = false;
}

// Problems are known already. The rest comes when the server answers.
static void describe(Side *side, size_t offset, bool of_mouse) {
    Match place;
    char *text = problems_at(side, offset, &place);
    bool word = walk_is_word(side->editor.buffer, offset);
    close_popup();

    if (text) {
        open_popup(side, text, place, of_mouse);
    }

    if (word) {
        walk_word(side->editor.buffer, offset, &app.described_word.start, &app.described_word.end);
        app.popup_side = side;
        app.popup_of_mouse = of_mouse;
        app.describing = server_describe(app.server, side->path, offset, described);
    }

    if (!text && !app.describing && !of_mouse) {
        open_note("No information found.");
    }
}

static size_t word_near_cursor(void) {
    const Buffer *buffer = app.side->editor.buffer;
    size_t head = app.side->editor.selections[0].head;
    size_t before = head > 0 ? walk_previous(buffer, head) : 0;

    return !walk_is_word(buffer, head) && walk_is_word(buffer, before) ? before : head;
}

// Nobody who clicks is waiting for information, and a hand is never quite still.
static void keep_quiet(float x, float y) {
    app.clicked = true;
    app.clicked_x = x;
    app.clicked_y = y;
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
    Side *side = side_at(app.mouse_x);

    if (app.active && !app.clicked && !app.popup && !app.preview.path && !app.describing && !suggestions_visible() &&
        app.drag == DRAG_NONE && !over_find_bar(app.mouse_x, app.mouse_y) &&
        character_at(side, app.mouse_x, app.mouse_y, &offset)) {
        describe(side, offset, true);
    }
}

static void go_to_problem(bool forward) {
    size_t count;
    const Problem *problems = server_problems(app.server, app.side->path, &count);
    size_t head = app.side->editor.selections[0].head;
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
    editor_select(&app.side->editor, found->start, found->start);
    scroll_to_cursor(&app.side->view, &app.side->editor, REVEAL_CENTER);
    Match place;
    char *text = problems_at(app.side, found->start, &place);
    open_popup(app.side, text, place, false);
}

static void refresh(uint64_t revision_before) {
    if (app.left.editor.revision != revision_before) {
        app.typing = true;
        syntax_update(app.left.syntax, app.left.editor.buffer);
        server_update(app.server, app.left.editor.buffer);
        platform_title(app.left.path, modified());
        app.find_missing = false;
        app.find_origin = selection_start(&app.left.editor.selections[0]);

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
    syntax_close(app.left.syntax);
    app.left.syntax = syntax_open(app.left.path, app.left.editor.buffer);
}

// Splits the window in two while the right side is open.
static void place_sides(void) {
    bool open = app.right.path;
    app.left.view.width = open ? floorf(app.width / 2) : app.width;
    app.left.view.height = app.height;
    app.right.x = app.left.view.width + 1;
    app.right.y = source_header_height(&app.right.view);
    app.right.view.width = fmaxf(app.width - app.right.x, 1);
    app.right.view.height = fmaxf(app.height - app.right.y, 1);
    scroll_by(&app.left.view, &app.left.editor, 0, 0);
    scroll_by(&app.right.view, &app.right.editor, 0, 0);
}

static void close_find(void) {
    app.finding = false;
    app.find_focused = false;
    editor_compose(&app.field, "", 0, 0);
    platform_redraw();
}

static void focus(Side *side) {
    if (app.side == side) {
        return;
    }

    close_popup();
    close_suggestions();
    close_find();
    app.side = side;
    app.drag = DRAG_NONE;
    restart_blink();
    platform_redraw();
}

static bool same_stamp(FileStamp a, FileStamp b) {
    return a.file == b.file && a.size == b.size && a.modified == b.modified;
}

static bool exists(FileStamp stamp) {
    return stamp.file != 0;
}

// The server may name it by another path, such as where a link leads.
static bool is_on_left(const char *path) {
    if (!app.left.path) {
        return false;
    }

    FileStamp left = platform_stamp(app.left.path);

    return strcmp(app.left.path, path) == 0 || (exists(left) && same_stamp(left, platform_stamp(path)));
}

static bool load(Side *side, const char *path, char error[ERROR_LIMIT]) {
    LoadedFile file;

    if (!document_load(path, &file, error)) {
        return false;
    }

    char *own = duplicate(path);
    unload(side);
    editor_close(&side->editor);
    editor_open(&side->editor, file.bytes, file.length);
    side->path = own;
    side->stamp = file.stamp;
    side->view.scroll_x = 0;
    side->view.scroll_y = 0;
    side->view.widest = 0;
    side->syntax = syntax_open(own, side->editor.buffer);
    platform_redraw();

    return true;
}

static bool load_right(const char *path, char error[ERROR_LIMIT]) {
    if (!load(&app.right, path, error)) {
        return false;
    }

    server_show(app.server, app.right.path, app.right.editor.buffer);
    place_sides();
    platform_redraw();

    return true;
}

// Those on the left stay for as long as its file does.
static void forget_visits(bool of_left) {
    size_t kept = 0;

    for (size_t i = 0; i < app.visit_count; i++) {
        if (!of_left && is_on_left(app.visits[i].path)) {
            app.visits[kept++] = app.visits[i];
        } else {
            free(app.visits[i].path);
        }
    }

    app.visit_count = kept;
}

static void close_right(void) {
    focus(&app.left);
    server_show(app.server, NULL, NULL);
    unload(&app.right);
    forget_visits(false);
    place_sides();
    platform_redraw();
}

bool app_close_source(void) {
    if (app.preview.path) {
        close_preview();
        return true;
    }

    if (!app.right.path || app.side != &app.right) {
        return false;
    }

    close_right();

    return true;
}

static void reload_right(void) {
    char error[ERROR_LIMIT];
    double scroll_y = app.right.view.scroll_y;
    Position position = position_at(app.right.editor.buffer, app.right.editor.selections[0].head);

    if (app.popup_side == &app.right) {
        close_popup();
    }

    if (app.side == &app.right) {
        app.drag = DRAG_NONE;
    }

    if (!load_right(app.right.path, error)) {
        close_right();
        return;
    }

    size_t head = position_offset(app.right.editor.buffer, position);
    editor_select(&app.right.editor, head, head);
    scroll_by(&app.right.view, &app.right.editor, 0, scroll_y);
}

static void open_language(void) {
    open_syntax();
    app.server = server_open(app.server, app.left.path, app.left.editor.buffer);

    if (app.right.path && is_on_left(app.right.path)) {
        close_right();
    } else if (app.right.path) {
        server_show(app.server, app.right.path, app.right.editor.buffer);
    }
}

static void language_installed(void) {
    if (!app.left.syntax) {
        open_syntax();
        platform_redraw();
    }

    if (app.right.path && !app.right.syntax) {
        app.right.syntax = syntax_open(app.right.path, app.right.editor.buffer);
        platform_redraw();
    }
}

static void set_document(char *bytes, size_t length, char *path, FileStamp stamp, bool byte_order_mark) {
    clear_marks();
    close_suggestions();
    editor_close(&app.left.editor);
    editor_open(&app.left.editor, bytes, length);

    if (!path || !app.left.path || strcmp(path, app.left.path) != 0) {
        forget_visits(true);
    }

    free(app.left.path);
    app.left.path = path;
    open_language();
    app.left.stamp = stamp;
    app.byte_order_mark = byte_order_mark;
    app.saved_revision = app.left.editor.revision;
    app.left.view.scroll_x = 0;
    app.left.view.scroll_y = 0;
    app.left.view.widest = 0;
    close_popup();
    app.typing = false;
    app.find_missing = false;
    app.find_origin = 0;
    platform_title(app.left.path, false);
    restart_blink();
    platform_redraw();
}


static void save(bool choose_path);

static void save_done(void *context) {
    SaveJob *job = context;
    app.saving = false;

    if (job->succeeded) {
        app.saved_revision = job->revision;
        app.left.stamp = job->stamp;
        server_saved(app.server);
        platform_title(app.left.path, modified());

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

static void save(bool choose_path) {
    if (app.saving) {
        app.save_again = true;
        app.save_again_as |= choose_path;
        return;
    }

    if (!app.left.path || choose_path) {
        char *path = platform_choose_save(app.left.path ? display_name() : "Untitled.txt");

        if (!path) {
            app.quit_after_save = false;
            return;
        }

        // The save panel has already asked about replacing an existing file.
        forget_visits(true);
        free(app.left.path);
        app.left.path = path;
        open_language();
        app.left.stamp = platform_stamp(path);
    }

    FileStamp now = platform_stamp(app.left.path);

    if (exists(now) && !same_stamp(now, app.left.stamp)) {
        static const char *const buttons[] = {"Overwrite", "Cancel"};
        char title[ERROR_LIMIT];
        snprintf(title, sizeof title, "“%s” changed on disk", display_name());

        if (platform_ask(title, "Another program changed it. Saving replaces those changes.", buttons, 2) != 0) {
            app.quit_after_save = false;
            return;
        }
    }

    app.saving = true;
    SaveJob *job = save_job_new(app.left.path, app.left.editor.buffer, app.byte_order_mark, app.left.editor.revision);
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

    app.saved_revision = app.left.editor.revision;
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
        snprintf(title, sizeof title, "Couldn’t open “%.150s”", name_of(path));
        tell(title, error);
        return;
    }

    focus(&app.left);
    set_document(file.bytes, file.length, duplicate(path), file.stamp, file.byte_order_mark);
}

static bool on_screen(const char *path) {
    return is_on_left(path) || (app.right.path && strcmp(app.right.path, path) == 0);
}

static void tell_unreadable(const char *path, const char *error) {
    size_t size = strlen(path) + strlen(error) + sizeof "Couldn’t open “”.\n\n";
    char *note = allocate(size);
    snprintf(note, size, "Couldn’t open “%s”.\n\n%s", path, error);
    open_note(note);
    free(note);
}

// Another file opens on the right, so that nothing is ever shown twice.
static bool go_to(const char *path, Position position) {
    Side *side = is_on_left(path) ? &app.left : &app.right;
    char error[ERROR_LIMIT];

    if (!on_screen(path) && !load_right(path, error)) {
        tell_unreadable(path, error);
        return false;
    }

    close_popup();
    focus(side);
    app.find_focused = false;
    size_t offset = position_offset(side->editor.buffer, position);
    editor_select(&side->editor, offset, offset);
    scroll_to_cursor(&side->view, &side->editor, REVEAL_CENTER);
    restart_blink();
    platform_redraw();

    return true;
}

static void go_to_new(const char *path, Position position) {
    const Side *from = app.define_side;
    Visit here = {duplicate(from->path), position_at(from->editor.buffer, app.define_from)};

    if (!go_to(path, position)) {
        free(here.path);
        return;
    }

    clear_marks();
    mark_word(app.side, app.side->editor.selections[0].head);

    // The right side may have gone from there to another file.
    if (from->path && strcmp(from->path, here.path) == 0) {
        mark_word(from, app.define_offset);
    }

    if (app.visit_count == VISIT_LIMIT) {
        free(app.visits[0].path);
        memmove(app.visits, app.visits + 1, --app.visit_count * sizeof *app.visits);
    }

    app.visits[app.visit_count++] = here;
}

static void open_preview(const char *path, Position position) {
    Side *preview = &app.preview;
    char error[ERROR_LIMIT];
    close_popup();

    if (!load(preview, path, error)) {
        tell_unreadable(path, error);
        return;
    }

    const Side *side = app.define_side;
    Box anchor = view_character(&side->view, &side->editor, app.define_offset);
    anchor.x += side->x;
    anchor.y += side->y;
    size_t offset = position_offset(preview->editor.buffer, position);
    size_t line = buffer_line_at(preview->editor.buffer, offset);
    editor_select(&preview->editor, offset, offset);

    View *view = &preview->view;
    *view = (View){.width = app.width, .height = app.height, .scale = side->view.scale, .font = side->view.font};
    Box box = preview_box(view, anchor, &preview->editor, line);
    float header = source_header_height(view);
    preview->x = box.x;
    preview->y = box.y + header;
    view->width = box.width;
    view->height = box.height - header;
    size_t first = preview_first_line(view, preview->editor.buffer, line);
    view->scroll_y = (double)first * (double)view->font.line_height;
    app.rows_scrolled = 0;
    mark_word(side, app.define_offset);
    mark_word(preview, offset);
}

static void open_previewed(void) {
    char *path = duplicate(app.preview.path);
    const Editor *editor = &app.preview.editor;
    Position position = position_at(editor->buffer, editor->selections[0].head);
    close_preview();
    go_to_new(path, position);
    free(path);
}

static void scroll_preview(float x, long rows) {
    View *view = &app.preview.view;
    scroll_by(view, &app.preview.editor, (double)x, (double)rows * (double)view->font.line_height);
    platform_redraw();
}

// Returns false if the command isn't for the preview.
static bool run_in_preview(Command command) {
    long page = (long)view_page(&app.preview.view);

    switch (command) {
    case COMMAND_NEWLINE:
        open_previewed();
        return true;
    case COMMAND_CANCEL:
        close_preview();
        return true;
    case COMMAND_UP:
        scroll_preview(0, -1);
        return true;
    case COMMAND_DOWN:
        scroll_preview(0, 1);
        return true;
    case COMMAND_PAGE_UP:
        scroll_preview(0, -page);
        return true;
    case COMMAND_PAGE_DOWN:
        scroll_preview(0, page);
        return true;
    default:
        return false;
    }
}

// Some servers answer a keyword, such as static in C, with the name that it belongs to.
static bool is_there_already(const char *path, Position position) {
    const Side *side = app.define_side;
    const Buffer *text = side->editor.buffer;

    if (is_on_left(path) ? side != &app.left : strcmp(path, side->path) != 0) {
        return false;
    }

    size_t offset = position_offset(text, position);
    bool keyword = syntax_kind_at(side->syntax, app.define_offset) == KIND_KEYWORD;
    Match word;
    walk_word(text, app.define_offset, &word.start, &word.end);

    return (offset >= word.start && offset < word.end) ||
           (keyword && buffer_line_at(text, offset) == buffer_line_at(text, app.define_offset));
}

static void defined(const char *path, Position position) {
    if (!path) {
        open_note_at(app.define_side, app.define_offset, "No definition found.");
    } else if (is_there_already(path, position)) {
        open_note_at(app.define_side, app.define_offset, "This is the definition.");
    } else if (on_screen(path)) {
        go_to_new(path, position);
    } else {
        open_preview(path, position);
    }
}

static void define(size_t offset, size_t from) {
    app.define_side = app.side;
    app.define_offset = offset;
    app.define_from = from;

    if (!server_define(app.server, app.side->path, offset, defined)) {
        open_note_at(app.side, offset, "No definition found.");
    }
}

static void go_back(void) {
    if (app.visit_count > 0) {
        Visit visit = app.visits[--app.visit_count];
        go_to(visit.path, visit.position);
        free(visit.path);
    }
}

static void new_document(void) {
    if (may_discard(false)) {
        focus(&app.left);
        set_document(NULL, 0, NULL, (FileStamp){0}, false);
    }
}

static void reload_right_if_changed(void) {
    if (app.right.path) {
        FileStamp now = platform_stamp(app.right.path);

        if (exists(now) && !same_stamp(now, app.right.stamp)) {
            reload_right();
        }
    }
}

static void reload_if_changed(void) {
    if (!app.left.path || app.saving || modified()) {
        return;
    }

    FileStamp now = platform_stamp(app.left.path);
    LoadedFile file;
    char error[ERROR_LIMIT];

    if (!exists(now) || same_stamp(now, app.left.stamp) || !document_load(app.left.path, &file, error)) {
        return;
    }

    double scroll_y = app.left.view.scroll_y;
    size_t line = buffer_line_at(app.left.editor.buffer, app.left.editor.selections[0].head);
    set_document(file.bytes, file.length, duplicate(app.left.path), file.stamp, file.byte_order_mark);
    size_t last = buffer_line_count(app.left.editor.buffer) - 1;
    size_t head = buffer_line_start(app.left.editor.buffer, line < last ? line : last);
    editor_select(&app.left.editor, head, head);
    scroll_by(&app.left.view, &app.left.editor, 0, scroll_y);
}


static char *query_text(size_t *length) {
    *length = buffer_length(app.field.buffer);
    char *query = allocate(*length);
    buffer_read(app.field.buffer, 0, *length, query);

    return query;
}

static void go_to_match(Match match) {
    editor_select(&app.side->editor, match.start, match.end);
    scroll_to_cursor(&app.side->view, &app.side->editor, REVEAL_CENTER);
}

static void find(bool forward, size_t from) {
    size_t length;
    char *query = query_text(&length);
    const Buffer *buffer = app.side->editor.buffer;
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
        editor_select(&app.side->editor, app.find_origin, app.find_origin);
        return;
    }

    find(true, app.find_origin);
}

static void open_find(void) {
    const Selection *selection = &app.side->editor.selections[0];
    size_t start = selection_start(selection);
    size_t length = selection_end(selection) - start;
    const Buffer *buffer = app.side->editor.buffer;
    bool one_line = buffer_line_at(buffer, start) == buffer_line_at(buffer, start + length);
    app.finding = true;
    app.find_focused = true;
    app.find_origin = start;
    app.find_missing = false;
    editor_run(&app.field, COMMAND_SELECT_ALL, false, 1);

    if (length > 0 && length < 1000 && one_line) {
        char *text = allocate(length);
        buffer_read(buffer, start, length, text);
        editor_insert(&app.field, text, length, EDIT_OTHER);
        editor_run(&app.field, COMMAND_SELECT_ALL, false, 1);
        free(text);
    }
}

static void find_again(bool forward) {
    const Selection *selection = &app.side->editor.selections[0];

    if (buffer_length(app.field.buffer) == 0) {
        open_find();
        return;
    }

    find(forward, forward ? selection_end(selection) : selection_start(selection));
    app.find_origin = selection_start(&app.side->editor.selections[0]);
}


static void set_font_size(float size) {
    size = size < 8 ? 8 : size > 40 ? 40 : size;
    app.font_size = size;
    Side *sides[] = {&app.left, &app.right};

    for (size_t i = 0; i < 2; i++) {
        View *view = &sides[i]->view;
        double line = view->scroll_y / (double)view->font.line_height;
        view->font = platform_font(size, view->scale);
        view->scroll_y = line * (double)view->font.line_height;
    }

    place_sides();
}

static bool run_app_command(Command command) {
    switch (command) {
    case COMMAND_SUGGEST:
        app.find_focused = false;

        if (app.side == &app.left) {
            ask_for_suggestions(0);
        }
        return true;
    case COMMAND_DESCRIBE:
        app.find_focused = false;
        describe(app.side, word_near_cursor(), false);
        return true;
    case COMMAND_DEFINE:
        app.find_focused = false;
        define(word_near_cursor(), app.side->editor.selections[0].head);
        return true;
    case COMMAND_GO_BACK:
        go_back();
        return true;
    case COMMAND_FOCUS_LEFT:
        focus(&app.left);
        return true;
    case COMMAND_FOCUS_RIGHT:
        if (app.right.path) {
            focus(&app.right);
        }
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
            size_t head = app.side->editor.selections[0].head;
            editor_select(&app.side->editor, head, head);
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

static bool only_reads(Command command) {
    return command_moves(command) || command == COMMAND_SELECT_ALL || command == COMMAND_SELECT_LINE ||
           command == COMMAND_COPY;
}

static void run(Command command, bool extend) {
    uint64_t before = app.left.editor.revision;

    if (app.preview.path && !extend && run_in_preview(command)) {
        return;
    }

    clear_marks();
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

    if (editor == &app.right.editor && !only_reads(command)) {
        return;
    }

    uint64_t field_before = app.field.revision;
    editor_run(editor, command, extend, view_page(&app.side->view));

    if (editor == &app.field) {
        update_find(app.field.revision != field_before);
    } else if (command != COMMAND_SELECT_ALL && command != COMMAND_COPY) {
        scroll_to_cursor(&app.side->view, &app.side->editor, REVEAL_NEAREST);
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
        refresh(app.left.editor.revision);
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
    clear_marks();
    Editor *editor = focused();

    if (editor == &app.right.editor) {
        return;
    }

    uint64_t before = app.left.editor.revision;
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
        bool may_add = !opens || syntax_may_pair(app.left.syntax, editor->selections[0].head, text[0]);
        pairs_type(editor, text, length, may_add);
    }

    if (editor == &app.field) {
        update_find(app.field.revision != field_before);
    } else {
        scroll_to_cursor(&app.left.view, &app.left.editor, REVEAL_NEAREST);
    }

    refresh(before);

    if (editor == &app.field || start != NO_REPLACEMENT) {
        close_suggestions();
    } else {
        suggest_after_typing(text, length);
    }
}

void app_compose(const char *text, size_t length, size_t cursor) {
    clear_marks();
    if (focused() == &app.right.editor) {
        return;
    }

    uint64_t before = app.left.editor.revision;
    close_popup();
    close_suggestions();
    editor_compose(focused(), text, length, cursor);

    if (focused() == &app.left.editor) {
        scroll_to_cursor(&app.left.view, &app.left.editor, REVEAL_NEAREST);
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
    Box cursor;

    if (focused() == &app.field) {
        Box box = find_bar_box(&app.side->view);
        View inner = find_bar_view(&app.side->view, &app.field);
        cursor = view_cursor(&inner, &app.field);
        cursor.x += box.x + 12 - view_text_left(&inner, &app.field);
        cursor.y = box.y + 8;
    } else {
        cursor = view_cursor(&app.side->view, &app.side->editor);
    }

    cursor.x += app.side->x;
    cursor.y += app.side->y;

    return cursor;
}


static size_t field_offset(float x) {
    Box box = find_bar_box(&app.side->view);
    View inner = find_bar_view(&app.side->view, &app.field);
    float left = x - app.side->x - box.x - 12 + view_text_left(&inner, &app.field);

    return view_offset_at(&inner, &app.field, left, VIEW_TOP + 1);
}

bool app_over_text(float x, float y) {
    if (over_preview(x, y) || over_popup(x, y) || over_suggestions(x, y)) {
        return false;
    }

    const Side *side = side_at(x);

    return over_find_bar(x, y) || (y >= side->y && x - side->x < side->view.width - SCROLLBAR_WIDTH);
}

static Match unit_at(size_t offset, int clicks) {
    const Buffer *buffer = app.side->editor.buffer;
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
    Match unit = unit_at(view_offset_at(&app.side->view, &app.side->editor, app.drag_x - app.side->x,
                                      app.drag_y - app.side->y), app.drag_clicks);

    if (unit.start < app.drag_origin.start) {
        editor_select(&app.side->editor, app.drag_origin.end, unit.start);
    } else {
        editor_select(&app.side->editor, app.drag_origin.start, unit.end);
    }
}

static void drag_tick(void *unused) {
    (void)unused;
    app.drag_ticking = false;
    float y = app.drag_y - app.side->y;
    float height = app.side->view.height;
    float over = y < 0 ? y : y > height ? y - height : 0;

    if (app.drag != DRAG_TEXT || over == 0) {
        return;
    }

    scroll_by(&app.side->view, &app.side->editor, 0, (double)over * 0.3);
    drag_text();
    platform_redraw();
    app.drag_ticking = true;
    platform_after(1.0 / 60, drag_tick, NULL);
}

void app_mouse_down(float x, float y, int clicks, bool extend) {
    if (over_popup(x, y)) {
        return;
    }

    keep_quiet(x, y);

    if (over_preview(x, y)) {
        if (y < app.preview.y) {
            open_previewed();
        }

        return;
    }

    clear_marks();
    close_popup();

    if (over_suggestions(x, y)) {
        uint64_t before = app.left.editor.revision;
        app.suggestions.selected = suggestion_at(&app.left.view, suggestions_box(), &app.suggestions, y);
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

        refresh(app.left.editor.revision);
        return;
    }

    focus(side_at(x));
    float left = x - app.side->x;
    float top = y - app.side->y;

    if (top < 0) {
        return;
    }

    Box handle = scroll_handle(&app.side->view, &app.side->editor);

    if (handle.height > 0 && left >= handle.x) {
        app.drag = DRAG_SCROLLBAR;
        app.drag_offset = inside(handle, left, top) ? top - handle.y : handle.height / 2;
        app_mouse_drag(x, y);
        return;
    }

    app.find_focused = false;
    app.drag = DRAG_TEXT;
    app.drag_clicks = clicks;
    app.drag_origin = unit_at(view_offset_at(&app.side->view, &app.side->editor, left, top), clicks);

    if (extend) {
        size_t anchor = app.side->editor.selections[0].anchor;
        app.drag_origin = (Match){anchor, anchor};
        drag_text();
    } else {
        editor_select(&app.side->editor, app.drag_origin.start, app.drag_origin.end);
    }

    refresh(app.left.editor.revision);
}

void app_follow(float x, float y) {
    if (over_find_bar(x, y) || !app_over_text(x, y)) {
        app_mouse_down(x, y, 1, false);
        return;
    }

    keep_quiet(x, y);
    clear_marks();
    focus(side_at(x));
    close_popup();
    close_suggestions();
    size_t offset;

    // Servers take what is next to a name for the name itself.
    if (character_at(app.side, x, y, &offset) && walk_is_word(app.side->editor.buffer, offset)) {
        app.find_focused = false;
        define(offset, offset);
    }
}

void app_mouse_drag(float x, float y) {
    app.drag_x = x;
    app.drag_y = y;
    keep_quiet(x, y);

    switch (app.drag) {
    case DRAG_NONE:
        return;
    case DRAG_SCROLLBAR:
        scroll_drag(&app.side->view, &app.side->editor, y - app.side->y - app.drag_offset);
        break;
    case DRAG_FIELD:
        editor_select(&app.field, app.field.selections[0].anchor, field_offset(x));
        break;
    case DRAG_TEXT:
        drag_text();

        if (!app.drag_ticking && (y < app.side->y || y > app.side->y + app.side->view.height)) {
            app.drag_ticking = true;
            platform_after(1.0 / 60, drag_tick, NULL);
        }
        break;
    }

    refresh(app.left.editor.revision);
}

void app_mouse_up(void) {
    app.drag = DRAG_NONE;
}

void app_mouse_move(float x, float y) {
    app.mouse_x = x;
    app.mouse_y = y;
    app.mouse_moved = platform_time();
    float far = app.left.view.font.line_height;
    app.clicked &= fabsf(x - app.clicked_x) < far && fabsf(y - app.clicked_y) < far;

    if ((app.popup || app.describing) && app.popup_of_mouse) {
        size_t offset;
        Match place = app.popup ? app.popup_place : app.described_word;
        bool over = side_at(x) == app.popup_side && character_at(app.popup_side, x, y, &offset) &&
                    offset >= place.start && offset < place.end;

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
    if (over_preview(app.mouse_x, app.mouse_y)) {
        scroll_preview(x, scrolled_rows(y));
        return;
    }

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
    Side *side = side_at(app.mouse_x);
    scroll_by(&side->view, &side->editor, (double)x, (double)y);
    platform_redraw();
}


void app_resize(float width, float height, float scale) {
    bool scale_changed = scale != app.left.view.scale;

    if (scale_changed || width != app.width || height != app.height) {
        close_suggestions();
        close_preview();
    }

    app.width = width;
    app.height = height;

    if (scale_changed) {
        app.left.view.scale = scale;
        app.right.view.scale = scale;
        app.left.view.font = platform_font(app.font_size, scale);
        app.right.view.font = app.left.view.font;
    }

    place_sides();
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
        reload_right_if_changed();
    }

    restart_blink();
    platform_redraw();
}

static size_t marks_on(const Side *side, Match marks[MARK_LIMIT]) {
    size_t count = 0;

    for (size_t i = 0; i < app.mark_count; i++) {
        if (app.marks[i].side == side) {
            marks[count++] = app.marks[i].place;
        }
    }

    return count;
}

static void draw_side(Side *side, const Theme *theme, const char *query, size_t length) {
    bool focused_here = side == app.side;
    DrawOptions options = {.syntax = side->syntax, .cursor_visible = cursor_visible() && focused() == &side->editor};
    options.query = focused_here ? query : NULL;
    options.query_length = focused_here ? length : 0;
    options.problems = server_problems(app.server, side->path, &options.problem_count);
    options.message_visible = !app.typing && !app.popup && !suggestions_visible();
    Match marks[MARK_LIMIT];
    options.marks = marks;
    options.mark_count = marks_on(side, marks);
    draw_editor(&app.frame, &side->view, &side->editor, theme, options);
}

static void draw_right(const Theme *theme, const char *query, size_t length) {
    size_t first = app.frame.count;
    frame_rectangle(&app.frame, 0, 0, app.right.view.width, app.right.view.height, theme->background);
    draw_side(&app.right, theme, query, length);
    frame_move(&app.frame, first, app.right.x, app.right.y);
    first = app.frame.count;
    draw_source_header(&app.frame, &app.right.view, theme, app.right.path, "read only",
                       app.side == &app.right);
    frame_move(&app.frame, first, app.right.x, 0);
    frame_rectangle(&app.frame, app.right.x - 1, 0, 1, app.height, theme->border);
}

const Frame *app_draw(void) {
    const Theme *theme = theme_for(app.dark);
    size_t length = 0;
    char *query = app.finding ? query_text(&length) : NULL;
    bool in_field = focused() == &app.field;
    frame_begin(&app.frame, theme->background);
    draw_side(&app.left, theme, query, length);

    if (app.right.path) {
        draw_right(theme, query, length);
    }

    size_t first = app.frame.count;

    if (app.popup) {
        draw_popup(&app.frame, &app.popup_side->view, theme, popup_anchor(), app.popup, app.popup_top);
        frame_move(&app.frame, first, app.popup_side->x, app.popup_side->y);
        first = app.frame.count;
    }

    if (app.finding) {
        draw_find_bar(&app.frame, &app.side->view, &app.field, theme,
                      (FindBarState){in_field, cursor_visible(), app.find_missing});
        frame_move(&app.frame, first, app.side->x, app.side->y);
    }

    if (app.preview.path) {
        Match marks[MARK_LIMIT];
        DrawOptions options = {.syntax = app.preview.syntax, .marks = marks};
        options.mark_count = marks_on(&app.preview, marks);
        draw_preview(&app.frame, preview_place(), &app.preview.view, &app.preview.editor, theme, app.preview.path,
                     options);
    }

    if (suggestions_visible()) {
        bool incomplete;
        const Suggestion *suggestions = server_suggestions(app.server, &length, &incomplete);
        draw_suggestions(&app.frame, &app.left.view, theme, suggestions_box(), suggestions, &app.suggestions);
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
    const char *name = recovered.path ? name_of(recovered.path) : "Untitled";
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
    platform_title(app.left.path, true);
    schedule_recovery();

    return true;
}

void app_start(const char *path) {
    app.active = true;
    app.font_size = DEFAULT_FONT_SIZE;
    app.width = 800;
    app.height = 600;
    app.left.view = (View){.scale = 2, .font = platform_font(DEFAULT_FONT_SIZE, 2)};
    app.right.view = app.left.view;
    app.preview.view = app.left.view;
    app.side = &app.left;
    editor_open(&app.left.editor, NULL, 0);
    editor_open(&app.right.editor, NULL, 0);
    editor_open(&app.preview.editor, NULL, 0);
    editor_open(&app.field, NULL, 0);
    app.field.single_line = true;
    place_sides();
    set_document(NULL, 0, NULL, (FileStamp){0}, false);

    if (!restore_orphan() && path) {
        app_open(path);
    }

    install_languages(language_installed);
}

void app_stop(void) {
    close_suggestions();
    syntax_close(app.left.syntax);
    syntax_close(app.right.syntax);
    syntax_close(app.preview.syntax);
    server_close(app.server);
    editor_close(&app.left.editor);
    editor_close(&app.right.editor);
    editor_close(&app.preview.editor);
    editor_close(&app.field);
    frame_free(&app.frame);
    free(app.left.path);
    free(app.right.path);
    free(app.preview.path);
    free(app.orphan);
    free(app.input_text);
    free(app.popup);
    forget_visits(true);

    unsigned generation = app.blink_generation + 1;
    memset(&app, 0, sizeof app);
    app.blink_generation = generation;
}
