#include "naming.h"

#include "app.h"
#include "blinking.h"
#include "changing.h"
#include "documents/tabs.h"
#include "editor/text/allocate.h"
#include "language/information.h"
#include "language/suggesting.h"
#include "sidebar.h"
#include "sides.h"
#include "view/draw.h"
#include "view/file_list.h"

#include <string.h>

static struct {
    bool open;
    Editor field;
    char *in;  // NULL if the name is for something that is there.
    char *old; // Its path, or NULL.
    bool folder;
    bool wrong;
} naming;

static char *typed_name(void) {
    size_t length = buffer_length(naming.field.buffer);
    char *name = allocate(length + 1);
    buffer_read(naming.field.buffer, 0, length, name);
    name[length] = 0;

    return name;
}

// The system would take more names than this, but not ones that anybody could find again.
static bool is_usable(const char *name, size_t length) {
    for (size_t i = 0; i < length; i++) {
        if ((unsigned char)name[i] < ' ' || name[i] == 0x7F || name[i] == '/') {
            return false;
        }
    }

    return length > 0 && name[0] != ' ' && name[length - 1] != ' ' && strcmp(name, ".") != 0 && strcmp(name, "..") != 0;
}

static char *typed_path(const char *name) {
    char *folder = naming.in ? duplicate(naming.in) : folder_of(naming.old);
    char *path = path_in_folder(folder, name);
    free(folder);

    return path;
}

void check_name(void) {
    if (!naming.open) {
        return;
    }

    char *name = typed_name();
    char *path = typed_path(name);
    FileStamp stamp = platform_stamp(path);
    bool same = naming.old && strcmp(naming.old, path) == 0;
    // Another case of the same name leads to the same file.
    bool taken = exists(stamp) && !(naming.old && same_stamp(stamp, platform_stamp(naming.old)));
    naming.wrong = *name && !same && (!is_usable(name, buffer_length(naming.field.buffer)) || taken);
    free(name);
    free(path);
}

static void show_change(void) {
    check_name();
    restart_blink();
    platform_redraw();
}

static void open_field(const char *name) {
    close_popup();
    close_suggestions();
    size_t length = strlen(name);
    char *text = allocate(length);
    memcpy(text, name, length);
    editor_open(&naming.field, text, length);
    naming.field.single_line = true;
    naming.open = true;
}

void name_new(const char *in, bool folder) {
    char *own = duplicate(in);
    cancel_name();
    naming.in = own;
    naming.folder = folder;
    open_field("");
    show_change();
}

void name_again(const char *path) {
    char *own = duplicate(path);
    cancel_name();
    naming.old = own;
    naming.folder = platform_is_folder(path);
    const char *name = name_of(own);
    open_field(name);
    // Only what comes before the ending, which most new names keep.
    const char *dot = naming.folder ? NULL : strrchr(name, '.');
    editor_select(&naming.field, 0, dot && dot > name ? (size_t)(dot - name) : strlen(name));
    show_change();
}

bool is_naming(void) {
    return naming.open;
}

Editor *name_field(void) {
    return &naming.field;
}

const char *new_name_folder(void) {
    return naming.in;
}

const char *old_name_path(void) {
    return naming.old;
}

void cancel_name(void) {
    if (naming.open) {
        editor_close(&naming.field);
        free(naming.in);
        free(naming.old);
        memset(&naming, 0, sizeof naming);
        restart_blink();
        platform_redraw();
    }
}

void finish_name(void) {
    check_name();
    char *name = typed_name();
    char *path = typed_path(name);
    bool nothing = !*name || (naming.old && strcmp(naming.old, path) == 0);
    bool folder = naming.folder;
    bool new = naming.in;
    char *old = naming.old ? duplicate(naming.old) : NULL;

    if (nothing) {
        cancel_name();
    } else if (!naming.wrong && (old ? change_name(old, path) : folder ? make_folder(path) : make_file(path))) {
        cancel_name();

        if (new && !folder) {
            leave_rows();
            app_open(path);
        }
    }

    free(old);
    free(name);
    free(path);
}

bool run_in_name(Command command, bool extend) {
    if (command == COMMAND_CANCEL) {
        cancel_name();
        return true;
    }

    if (!command_edits(command)) {
        return false;
    }

    editor_run(&naming.field, command, extend, 1);
    show_change();

    return true;
}

void type_in_name(const char *text, size_t length, size_t start, size_t end) {
    editor_compose(&naming.field, "", 0, 0);

    if (start != NO_REPLACEMENT) {
        editor_select(&naming.field, start, end);
    }

    editor_insert(&naming.field, text, length, start == NO_REPLACEMENT ? EDIT_TYPE : EDIT_OTHER);
    show_change();
}

void compose_in_name(const char *text, size_t length, size_t cursor) {
    editor_compose(&naming.field, text, length, cursor);
    show_change();
}

void click_name_field(Box text, float x, int clicks, bool extend) {
    size_t offset = field_offset(&app.left.view, &naming.field, text, x);
    editor_select(&naming.field, extend ? naming.field.selections[0].anchor : offset, offset);

    if (clicks >= 2) {
        editor_run(&naming.field, COMMAND_SELECT_ALL, false, 1);
    }

    show_change();
}

void drag_in_name_field(Box text, float x) {
    editor_select(&naming.field, naming.field.selections[0].anchor,
                  field_offset(&app.left.view, &naming.field, text, x));
    show_change();
}

void draw_name(Frame *frame, const View *view, const Theme *theme, float y, float width, size_t depth, bool open) {
    char *name = typed_name();
    FileRow row = {.name = name, .depth = depth, .folder = naming.folder, .open = open};
    draw_name_row(frame, view, theme, y, width, row, &naming.field, naming.wrong, cursor_visible());
    free(name);
}
