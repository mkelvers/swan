#include "syntax.h"

#include "coloring.h"
#include "editor/text/allocate.h"
#include "parsing.h"
#include "rules.h"

#include <string.h>

Syntax *syntax_open(Language *language, const Buffer *text) {
    if (!language || !prepare_language(language)) {
        return NULL;
    }

    Syntax *syntax = allocate(sizeof *syntax);
    *syntax = (Syntax){.language = language, .parser = ts_parser_new(), .text = buffer_copy(text)};
    ts_parser_set_language(syntax->parser, language->grammar);
    syntax->cursor = ts_query_cursor_new();
    start_parsing(syntax);

    return syntax;
}

static void follow_text(Syntax *syntax, const Buffer *text) {
    if (syntax->tree) {
        move_tree(syntax->tree, syntax->text, text);
    }

    buffer_free(syntax->text);
    syntax->text = buffer_copy(text);
    forget_blocks(syntax);
}

Syntax *syntax_replace(Syntax *old, Language *language, const Buffer *text) {
    Syntax *syntax = syntax_open(language, text);
    Syntax *shown = old;

    if (old && !old->tree) {
        shown = old->before;
        old->before = NULL;
        syntax_close(old);
    }

    if (shown && syntax && syntax->job) {
        follow_text(shown, text);
        syntax->before = shown;
    } else {
        syntax_close(shown);
    }

    return syntax;
}

void syntax_close(Syntax *syntax) {
    if (!syntax) {
        return;
    }

    syntax_close(syntax->before);
    stop_parsing(syntax);
    delete_tree(syntax->tree);
    buffer_free(syntax->text);
    ts_query_cursor_delete(syntax->cursor);
    ts_parser_delete(syntax->code_parser);
    forget_blocks(syntax);
    free(syntax->matches);
    free(syntax);
}

void syntax_update(Syntax *syntax, const Buffer *text) {
    if (!syntax) {
        return;
    }

    follow_text(syntax, text);

    if (syntax->before) {
        follow_text(syntax->before, text);
    }

    if (!syntax->job) {
        start_parsing(syntax);
    } else if (buffer_length(text) > SYNTAX_LIMIT) {
        atomic_store(&syntax->job->cancelled, true);
    }
}

static bool begins_line_comment(const Syntax *syntax, size_t offset) {
    const char *opening;

    for (int i = 0; (opening = language_setting(syntax->language, "line_comments", i)); i++) {
        char text[16];
        size_t length = strlen(opening);

        if (length > 0 && length <= sizeof text && buffer_read(syntax->text, offset, length, text) == length &&
            memcmp(text, opening, length) == 0) {
            return true;
        }
    }

    return false;
}

static bool in_string_or_comment(Syntax *syntax, size_t offset) {
    syntax = syntax->before ? syntax->before : syntax;

    if (!syntax->tree || offset == 0 || offset > buffer_length(syntax->text)) {
        return false;
    }

    char around[3] = {0};
    buffer_read(syntax->text, offset - 1, 2, around);

    // An empty '' is an error in C, so no rule matches it while its character is still to be typed.
    if (language_has(syntax->language, "empty_strings", around)) {
        return true;
    }

    size_t count = find_matches(syntax, offset - 1, offset);
    bool inside = false;

    // The innermost one comes last and decides, because a string can have code in it, and code strings.
    for (size_t i = 0; i < count; i++) {
        Match match = syntax->matches[i];

        bool decides = match.kind == KIND_STRING || match.kind == KIND_COMMENT || match.kind == KIND_TEXT;

        if (match.start >= offset || !decides) {
            continue;
        }

        // Text typed right after a line comment still belongs to it, unless the comment includes the line break.
        bool to_line_end =
            match.kind == KIND_COMMENT && around[0] != '\n' && begins_line_comment(syntax, match.start);

        if (offset < match.end || (offset == match.end && to_line_end)) {
            inside = match.kind != KIND_TEXT;
        }
    }

    return inside;
}

// "${" in the settings means that a { typed after a $ begins code, even inside a string.
static bool opens_code(const Syntax *syntax, size_t offset, char open) {
    char text[] = {0, open, 0};

    return offset > 0 && buffer_read(syntax->text, offset - 1, 1, text) == 1 &&
           language_has(syntax->language, "code_in_strings", text);
}

bool syntax_may_pair(Syntax *syntax, size_t offset, char open) {
    if (!syntax) {
        return true;
    }

    return !language_has(syntax->language, "unpaired", (char[]){open, 0}) &&
           (opens_code(syntax, offset, open) || !in_string_or_comment(syntax, offset));
}
