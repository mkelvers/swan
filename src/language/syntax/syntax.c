#include "syntax.h"

#include "coloring.h"
#include "editor/text/allocate.h"
#include "parsing.h"
#include "rules.h"

#include <string.h>

static Syntax *open_in(const Language *language, const Buffer *text) {
    Syntax *syntax = allocate(sizeof *syntax);
    *syntax = (Syntax){.language = language, .parser = ts_parser_new(), .text = buffer_copy(text)};
    ts_parser_set_language(syntax->parser, language->grammar);

    return syntax;
}

Syntax *syntax_open(const char *path, const Buffer *text) {
    Language *language = path ? language_for(path) : NULL;

    if (!language || !prepare_language(language)) {
        return NULL;
    }

    Syntax *syntax = open_in(language, text);
    start_parsing(syntax);

    return syntax;
}

Syntax *open_code(Syntax *around, const Language *language, const Buffer *text, int depth) {
    Syntax *syntax = open_in(language, text);
    syntax->around = around;
    syntax->depth = depth;
    start_parsing(syntax);

    return syntax;
}

void syntax_let_go(Syntax *syntax) {
    if (!syntax) {
        return;
    }

    for (size_t i = 0; i < syntax->part_count; i++) {
        syntax_let_go(syntax->parts[i].syntax);
    }

    stop_parsing(syntax);
    buffer_free(syntax->text);
    buffer_free(syntax->parsed);
    syntax->text = NULL;
    syntax->parsed = NULL;
}

void syntax_close(Syntax *syntax) {
    if (!syntax) {
        return;
    }

    syntax_let_go(syntax);

    for (size_t i = 0; i < syntax->part_count; i++) {
        syntax_close(syntax->parts[i].syntax);
    }

    for (size_t i = 0; i < DEPTH_LIMIT; i++) {
        if (syntax->cursors[i]) {
            ts_query_cursor_delete(syntax->cursors[i]);
        }
    }

    ts_parser_delete(syntax->parser);
    delete_tree(syntax->tree);
    forget_blocks(syntax);
    free(syntax->blocks);
    free(syntax->matches);
    free(syntax);
}

static size_t place_after(size_t place, Change change) {
    return place >= change.old_end ? place - change.old_end + change.new_end
           : place > change.start  ? change.start
                                   : place;
}

static void move_parts(Syntax *syntax, const Buffer *text) {
    Change change;

    if (syntax->part_count == 0 || !buffer_difference(syntax->text, text, &change)) {
        return;
    }

    for (size_t i = 0; i < syntax->part_count; i++) {
        Part *part = &syntax->parts[i];
        part->start = place_after(part->start, change);
        part->end = place_after(part->end, change);
        part->current = false;
    }
}

// How far a text is from the one parsed last. An undo can put back what was removed, so it is told by its age.
enum { SAME, OLDER, ONLY_REMOVED, ADDED };

static int distance(const Buffer *parsed, const Buffer *text) {
    Change change;

    if (!buffer_difference(parsed, text, &change)) {
        return SAME;
    }

    if (buffer_version(text) < buffer_version(parsed)) {
        return OLDER;
    }

    return change.new_end == change.start ? ONLY_REMOVED : ADDED;
}

// A typo can keep Tree-sitter busy for minutes, so its parse ends once an edit brings the text back. Typing on must not
// end one, or a file that is always slow would get no new colours until you stop.
static bool comes_back(const Syntax *syntax) {
    if (!syntax->tree) {
        return false;
    }

    const Buffer *parsing = syntax->job->text;
    int now = distance(syntax->parsed, syntax->text);
    int before = distance(syntax->parsed, parsing);

    // Of several edits that aren't parsed yet, an undo can take back only the last.
    return now < before || (now == before && now > OLDER && buffer_version(syntax->text) < buffer_version(parsing));
}

void syntax_update(Syntax *syntax, const Buffer *text) {
    if (!syntax) {
        return;
    }

    bool same = syntax->tree && !move_tree(syntax->tree, syntax->text, text);
    move_parts(syntax, text);
    buffer_free(syntax->text);
    syntax->text = buffer_copy(text);

    if (same) {
        return;
    }

    forget_blocks(syntax);

    if (!syntax->job) {
        start_parsing(syntax);
    } else if (buffer_length(text) > SYNTAX_LIMIT || comes_back(syntax)) {
        atomic_store(&syntax->job->cancelled, true);
    }
}

void syntax_language_installed(Syntax *syntax) {
    if (syntax) {
        forget_blocks(syntax);
    }
}

static bool begins_line_comment(const Syntax *syntax, const Language *language, size_t offset) {
    const char *opening;

    for (int i = 0; (opening = language_setting(language, "line_comments", i)); i++) {
        char text[16];
        size_t length = strlen(opening);

        if (length > 0 && length <= sizeof text && buffer_read(syntax->text, offset, length, text) == length &&
            memcmp(text, opening, length) == 0) {
            return true;
        }
    }

    return false;
}

static size_t find_matches_now(Syntax *syntax, size_t start, size_t end) {
    kept.needed = true;
    size_t count = find_matches(syntax, start, end);
    kept.needed = false;

    return count;
}

Kind syntax_kind_now(Syntax *syntax, size_t offset) {
    size_t count = syntax ? find_matches_now(syntax, offset, offset + 1) : 0;
    Kind kind = KIND_TEXT;

    for (size_t i = 0; i < count; i++) {
        Match match = syntax->matches[i];

        if (match.kind != CODE && match.start <= offset && offset < match.end) {
            kind = (Kind)match.kind;
        }
    }

    return kind;
}

// Also finds the language there, which can be another one than that of the file.
static bool in_string_or_comment(Syntax *syntax, size_t offset, const Language **language) {
    *language = syntax->language;

    if (!syntax->tree || offset == 0 || offset > buffer_length(syntax->text)) {
        return false;
    }

    size_t count = find_matches_now(syntax, offset - 1, offset);
    char around[3] = {0};
    buffer_read(syntax->text, offset - 1, 2, around);
    bool inside = false;

    // The innermost one comes last and decides, because a string can have code in it, and code strings.
    for (size_t i = 0; i < count; i++) {
        Match match = syntax->matches[i];
        bool decides = match.kind == KIND_STRING || match.kind == KIND_COMMENT || match.kind == KIND_TEXT;

        if (match.kind == CODE && match.start < offset && offset <= match.end) {
            *language = match.language;
            inside = false;
        }

        if (match.start >= offset || !decides) {
            continue;
        }

        // Text typed right after a line comment still belongs to it, unless the comment includes the line break.
        bool to_line_end = match.kind == KIND_COMMENT && around[0] != '\n' &&
                           begins_line_comment(syntax, *language, match.start);

        if (offset < match.end || (offset == match.end && to_line_end)) {
            inside = match.kind != KIND_TEXT;
        }
    }

    // An empty '' is an error in C, so no rule matches it while its character is still to be typed.
    return inside || language_has(*language, "empty_strings", around);
}

// "${" in the settings means that a { typed after a $ begins code, even inside a string.
static bool opens_code(const Syntax *syntax, const Language *language, size_t offset, char open) {
    char text[] = {0, open, 0};

    return offset > 0 && buffer_read(syntax->text, offset - 1, 1, text) == 1 &&
           language_has(language, "code_in_strings", text);
}

bool syntax_may_pair(Syntax *syntax, size_t offset, char open) {
    if (!syntax) {
        return true;
    }

    const Language *language;
    bool inside = in_string_or_comment(syntax, offset, &language);

    return !language_has(language, "unpaired", (char[]){open, 0}) &&
           (opens_code(syntax, language, offset, open) || !inside);
}
