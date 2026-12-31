#include "colouring.h"

#include "language/syntax/parsing.h"
#include "seam.h"

enum { PARSE_MS = 20000 };

static const char *const kind_names[] = {
    [KIND_TEXT] = "text",         [KIND_KEYWORD] = "keyword",   [KIND_STRING] = "string",
    [KIND_COMMENT] = "comment",   [KIND_NUMBER] = "number",     [KIND_FUNCTION] = "function",
    [KIND_TYPE] = "type",         [KIND_CONSTANT] = "constant", [KIND_PUNCTUATION] = "punctuation",
};

const char *kind_name(Kind kind) {
    return kind_names[kind];
}

// Only long code has a parse of its own, which can go on in the background.
static bool is_parsing(const Syntax *syntax) {
    bool parsing = syntax->job;

    for (size_t i = 0; i < syntax->part_count && !parsing; i++) {
        parsing = is_parsing(syntax->parts[i].syntax);
    }

    return parsing;
}

// What the window still waits for depends on how busy the computer is, so this waits for it.
static Kind final_kind(const Side *side, size_t offset, double until) {
    for (;;) {
#ifdef SHORT_CODE_BYTES // Older checkouts never wait for short code.
        kept.needed = true;
#endif
        Kind kind = syntax_kind_at(side->syntax, offset);
#ifdef SHORT_CODE_BYTES
        kept.needed = false;
#endif

        if (!side->syntax || !is_parsing(side->syntax) || now_ms() > until) {
            return kind;
        }

        pump(0.001); // The file can change meanwhile.
    }
}

void describe_colors(Json *json, const Side *side) {
#ifdef SHORT_CODE_BYTES
    kept.arrived++; // Looks up again what still waits.
#endif
    double until = now_ms() + PARSE_MS;
    size_t start = 0;
    Kind kind = final_kind(side, 0, until);
    json_open(json, "kinds", '[');

    for (size_t i = 1; side->syntax && i <= buffer_length(side->editor.buffer); i++) {
        Kind next = i < buffer_length(side->editor.buffer) ? final_kind(side, i, until) : KIND_COUNT;

        if (next != kind) {
            json_open(json, NULL, '[');
            json_number(json, NULL, (double)start);
            json_number(json, NULL, (double)i);
            json_text(json, NULL, kind_names[kind]);
            json_close(json, ']');
            start = i;
            kind = next;
        }
    }

    json_close(json, ']');
    const Syntax *syntax = side->syntax;
    const Language *language = syntax       ? syntax->language
                               : side->path ? language_of(side->path, side->editor.buffer)
                                            : NULL;
    const char *status = !language                      ? "no_language"
                         : !language->installed         ? "not_installed"
                         : !language->grammar           ? "grammar_failed"
                         : !language->rules             ? "rules_failed"
                         : !syntax                      ? "not_opened"
                         : is_parsing(syntax)           ? "parsing"
                         : !syntax->tree                ? "parsing_failed"
                                                        : "parsed";
    json_text(json, "language", language ? language->name : NULL);
    json_text(json, "status", status);
}
