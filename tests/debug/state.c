#include "state.h"

#include "documents/tabs.h"
#include "language/server/connection.h"
#include "language/uses.h"
#include "searching.h"
#include "seam.h"
#include "view/draw.h"
#include "workspace.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

enum { SHOWN = 20 };

static Module *modules;

void add_module(Module *module) {
    Module **link = &modules;

    while (*link && strcmp((*link)->name, module->name) < 0) {
        link = &(*link)->next;
    }

    module->next = *link;
    *link = module;
}

static int dump_depth;

void dump_begin(void) {
    dump_depth = 0;
}

// Clang's __builtin_dump_struct calls this with one of a few formats. What a pointer leads to may be gone, so only
// whether it is set is described.
int dump_part(Json *json, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);

    if (strcmp(format, " {\n") == 0) {
        dump_depth++;
    } else if (strchr(format, '}')) {
        dump_depth--;

        if (dump_depth > 0) {
            json_close(json, '}');
        }
    } else if (strncmp(format, "%s%s %s =", 9) == 0) {
        va_arg(arguments, const char *);
        const char *type = va_arg(arguments, const char *);
        const char *name = va_arg(arguments, const char *);
        const char *value = format + 9 + (format[9] == ' ');
        const char *kind = value + strspn(value, "%*\".0123456789lhzj");

        if (!*value) {
            json_open(json, name, '{');
        } else if (*kind == 'p' || *kind == 's') {
            const void *pointer = va_arg(arguments, const void *);
            const char *bracket = strchr(type, '[');

            if (value[0] == '*' && strncmp(type, "char[", 5) == 0) {
                json_bytes(json, name, pointer, strnlen(pointer, (size_t)atoi(bracket + 1)));
            } else if (value[0] == '*') {
                json_text(json, name, type);
            } else {
                json_text(json, name, pointer ? "set" : NULL);
            }
        } else if (*kind == 'f' || *kind == 'g') {
            json_number(json, name, va_arg(arguments, double));
        } else if (strcmp(type, "bool") == 0 || strcmp(type, "_Bool") == 0) {
            json_flag(json, name, va_arg(arguments, int));
        } else if (strchr(value, 'l') || strchr(value, 'z') || strchr(value, 'j')) {
            json_number(json, name, (double)va_arg(arguments, long long));
        } else if (*kind == 'u') {
            json_number(json, name, va_arg(arguments, unsigned));
        } else {
            json_number(json, name, va_arg(arguments, int));
        }
    }

    va_end(arguments);

    return 0;
}

static void add_place(Json *json, const char *name, const Buffer *text, size_t offset) {
    json_open(json, name, '{');
    size_t line = buffer_line_at(text, offset);
    json_number(json, "offset", (double)offset);
    json_number(json, "line", (double)line + 1);
    json_number(json, "byte", (double)(offset - buffer_line_start(text, line)));
    json_close(json, '}');
}

static void add_tabs(Json *json) {
    json_open(json, "tabs", '[');

    for (size_t i = 0; i < tab_count(); i++) {
        Tab *tab = tab_at(i);
        Side *side = side_of(tab);
        json_open(json, NULL, '{');
        json_text(json, "name", display_name(tab));
        json_text(json, "path", side->path);
        json_flag(json, "current", tab == current_tab());
        json_flag(json, "listing", tab->listing);
        json_flag(json, "modified", is_modified(tab));
        json_flag(json, "coloured", side->syntax);
        json_flag(json, "saving", is_being_saved(tab));
        json_flag(json, "recovery_on_disk", tab->recovery_on_disk);
        json_flag(json, "recovery_current", tab->recovery_on_disk && tab->recovery_revision == side->editor.revision);
        json_flag(json, "byte_order_mark", tab->byte_order_mark);
        json_flag(json, "old_lines_open", tab->old_lines);
        json_number(json, "bytes", (double)buffer_length(side->editor.buffer));
        json_number(json, "lines", (double)buffer_line_count(side->editor.buffer));
        json_number(json, "revision", (double)side->editor.revision);
        json_close(json, '}');
    }

    json_close(json, ']');
}

static void add_editor(Json *json) {
    const Editor *editor = &app.left.editor;
    const View *view = &app.left.view;
    json_open(json, "editor", '{');
    json_open(json, "selections", '[');

    for (size_t i = 0; i < editor->selection_count && i < SHOWN; i++) {
        json_open(json, NULL, '{');
        add_place(json, "start", editor->buffer, selection_start(&editor->selections[i]));
        add_place(json, "end", editor->buffer, selection_end(&editor->selections[i]));
        json_close(json, '}');
    }

    json_close(json, ']');
    json_number(json, "selection_count", (double)editor->selection_count);
    json_number(json, "tab_width", (double)editor->tab_width);
    json_flag(json, "indent_with_tabs", editor->indent_with_tabs);
    json_number(json, "undo_steps", (double)editor->history.past.count);
    json_number(json, "redo_steps", (double)editor->history.future.count);
    json_bytes(json, "composing", editor->composition.text, editor->composition.length);
    json_number(json, "scroll_x", view->scroll_x);
    json_number(json, "scroll_y", view->scroll_y);
    json_number(json, "width", view->width);
    json_number(json, "height", view->height);
    json_number(json, "cell_width", view->font.cell_width);
    json_number(json, "line_height", view->font.line_height);
    json_number(json, "x", app.left.x);
    json_number(json, "y", app.left.y);
    json_number(json, "text_x", app.left.x + view_text_left(view, editor));
    json_number(json, "first_line_y", app.left.y + view_line_top(view, 0));
    json_number(json, "gap_line", (double)view->gap_line);
    json_number(json, "gap_rows", (double)view->gap_rows);
    json_close(json, '}');
}

static void add_find(Json *json) {
    size_t length;
    char *query = visible_query(&length);
    json_open(json, "find", '{');
    json_flag(json, "open", is_finding());
    json_flag(json, "focused", in_find_field());
    json_bytes(json, "query", query ? query : "", length);
    json_close(json, '}');
    free(query);
}

static void add_problems(Json *json, size_t limit) {
    static const char *const severities[] = {"", "error", "warning", "information", "hint"};
    const Document *edited = &app.server->edited;
    json_open(json, "problems", '[');

    for (size_t i = 0; i < edited->problem_count && i < limit; i++) {
        const Problem *problem = &edited->problems[i];
        json_open(json, NULL, '{');
        add_place(json, "start", edited->text, problem->start);
        add_place(json, "end", edited->text, problem->end);
        json_text(json, "severity", severities[problem->severity]);
        json_text(json, "message", problem->message);
        json_close(json, '}');
    }

    json_close(json, ']');
}

static void add_suggestions(Json *json, size_t limit) {
    size_t count = 0;
    bool incomplete;
    const Suggestion *suggestions = app.server ? server_suggestions(app.server, &count, &incomplete) : NULL;
    json_open(json, "suggestions", '[');

    for (size_t i = 0; i < count && i < limit; i++) {
        json_text(json, NULL, suggestions[i].label);
    }

    json_close(json, ']');
}

static void add_server(Json *json) {
    const Server *server = app.server;

    if (!server) {
        json_text(json, "server", NULL);
        return;
    }

    json_open(json, "server", '{');
    json_text(json, "language", server->language->name);
    json_text(json, "program", language_server(server->language));
    json_text(json, "root", server->root);
    json_flag(json, "in_project", server->in_project);
    json_flag(json, "running", server->process);
    json_flag(json, "ready", server->ready);
    json_number(json, "starts", server->starts);
    json_number(json, "pid", process_pid(server->process));
    json_text(json, "file", server->edited.path);
    json_text(json, "uri", server->edited.uri);
    json_number(json, "header_folders", (double)server->header_count);
    json_number(json, "problem_count", (double)server->edited.problem_count);
    add_problems(json, SHOWN);
    json_number(json, "suggestion_count", (double)server->suggestion_count);
    add_suggestions(json, SHOWN);
    json_close(json, '}');
}

static void add_listing(Json *json, size_t limit) {
    static const char *const kinds[] = {"uses", "changes", "branch_changes"};
    static const char *const states[] = {"same", "added", "changed", "removed"};
    Listing *listing = current_listing();

    if (!listing) {
        json_text(json, "listing", NULL);
        return;
    }

    DrawOptions options = {0};
    prepare_listing(&options);
    const Buffer *text = app.left.editor.buffer;
    size_t lines = buffer_line_count(text);
    size_t files = 0;

    for (size_t i = 0; i < lines; i++) {
        files += options.lines[i].name;
    }

    json_open(json, "listing", '{');
    json_text(json, "kind", kinds[listing_kind(listing)]);
    json_text(json, "name", listing_name(listing));
    json_text(json, "folder", listing_folder(listing));
    json_number(json, "files", (double)files);
    json_number(json, "line_count", (double)lines);
    json_open(json, "lines", '[');

    for (size_t i = 0, use = 0; i < lines && i < limit; i++) {
        size_t start = buffer_line_start(text, i);
        size_t length = buffer_line_end(text, i) - start;
        char *line = malloc(length + 1);
        buffer_read(text, start, length, line);

        while (use < options.use_count && options.uses[use].start < start) {
            use++;
        }

        json_open(json, NULL, '{');
        json_flag(json, "file", options.lines[i].name);
        json_flag(json, "use", use < options.use_count && options.uses[use].start <= start + length);
        json_text(json, "state", states[options.lines[i].state]);
        json_number(json, "number", (double)options.lines[i].number);
        json_bytes(json, "text", line, length);
        json_close(json, '}');
        free(line);
    }

    json_close(json, ']');
    json_close(json, '}');
}

static void add_languages(Json *json) {
    size_t count;
    const Language *languages = languages_all(&count);
    json_open(json, "languages", '[');

    for (size_t i = 0; i < count; i++) {
        const Language *language = &languages[i];
        json_open(json, NULL, '{');
        json_text(json, "name", language->name);
        json_text(json, "folder", language->folder);
        json_flag(json, "installed", language->installed);
        json_text(json, "grammar", !language->prepared ? "not loaded" : language->grammar ? "loaded" : "failed");
        json_text(json, "rules", !language->prepared ? "not loaded" : language->rules ? "loaded" : "failed");
        json_text(json, "server", language_server(language));
        json_close(json, '}');
    }

    json_close(json, ']');
}

void describe_state(Json *json) {
    json_text(json, "workspace", workspace_folder());
    json_number(json, "width", app.width);
    json_number(json, "height", app.height);
    json_number(json, "font_size", app.font_size);
    add_tabs(json);

    if (current_tab()) {
        add_editor(json);
        add_find(json);
        add_listing(json, SHOWN);
    }

    add_server(json);

    for (Module *module = modules; module; module = module->next) {
        if (module->details) {
            module->details(json);
        }
    }

    json_open(json, "private", '{');

    for (Module *module = modules; module; module = module->next) {
        json_open(json, module->name, '{');
        module->describe(json);
        json_close(json, '}');
    }

    json_close(json, '}');
}

bool answer_with(Json *json, const char *what) {
    if (strcmp(what, "state") == 0) {
        describe_state(json);
    } else if (strcmp(what, "problems") == 0 && app.server) {
        add_problems(json, SIZE_MAX);
    } else if (strcmp(what, "suggestions") == 0) {
        add_suggestions(json, SIZE_MAX);
    } else if (strcmp(what, "listing") == 0 && current_tab()) {
        add_listing(json, SIZE_MAX);
    } else if (strcmp(what, "languages") == 0) {
        add_languages(json);
    } else if (strcmp(what, "uses") == 0 && current_tab()) {
        size_t count;
        const Use *uses = visible_uses(&count);
        json_open(json, "uses", '[');

        for (size_t i = 0; i < count; i++) {
            add_place(json, NULL, app.left.editor.buffer, uses[i].start);
        }

        json_close(json, ']');
    } else {
        return false;
    }

    return true;
}
