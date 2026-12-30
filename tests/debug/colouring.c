#include "colouring.h"

#include "language/syntax/parsing.h"

static const char *const kind_names[] = {
    [KIND_TEXT] = "text",         [KIND_KEYWORD] = "keyword",   [KIND_STRING] = "string",
    [KIND_COMMENT] = "comment",   [KIND_NUMBER] = "number",     [KIND_FUNCTION] = "function",
    [KIND_TYPE] = "type",         [KIND_CONSTANT] = "constant", [KIND_PUNCTUATION] = "punctuation",
};

const char *kind_name(Kind kind) {
    return kind_names[kind];
}

void describe_colors(Json *json, Syntax *syntax, const char *path, size_t length) {
    const Language *language = path ? language_for(path) : NULL;
    const char *status = !language                 ? "no_language"
                         : !language->installed    ? "not_installed"
                         : !language->grammar      ? "grammar_failed"
                         : !language->rules        ? "rules_failed"
                         : !syntax                 ? "not_opened"
                         : syntax->job             ? "parsing"
                         : !syntax->tree           ? "parsing_failed"
                                                   : "parsed";

    for (size_t i = 0; syntax && i < syntax->part_count; i++) {
        status = syntax->parts[i].syntax->job ? "parsing" : status;
    }

    json_text(json, "language", language ? language->name : NULL);
    json_text(json, "status", status);
    json_open(json, "kinds", '[');
#ifdef SHORT_CODE_BYTES // An older checkout never waits for short code.
    // How much of it still waits depends on how busy the computer is. This looks up again what does.
    kept.arrived++;
    kept.needed = true;
#endif
    size_t start = 0;
    Kind kind = syntax_kind_at(syntax, 0);

    for (size_t i = 1; syntax && i <= length; i++) {
        Kind next = i < length ? syntax_kind_at(syntax, i) : KIND_COUNT;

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

#ifdef SHORT_CODE_BYTES
    kept.needed = false;
#endif
    json_close(json, ']');
}
