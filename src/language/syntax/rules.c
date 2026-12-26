#include "rules.h"

#include "editor/text/allocate.h"

#include <string.h>
#include <tree_sitter/api.h>

static const char *const kind_names[] = {
    [KIND_TEXT] = "text",
    [KIND_KEYWORD] = "keyword",
    [KIND_STRING] = "string",
    [KIND_COMMENT] = "comment",
    [KIND_NUMBER] = "number",
    [KIND_FUNCTION] = "function",
    [KIND_TYPE] = "type",
    [KIND_CONSTANT] = "constant",
    [KIND_PUNCTUATION] = "punctuation",
    [CONSTANT_IF_UPPERCASE] = "constant_if_uppercase",
    [TYPE_IF_CAPITALIZED] = "type_if_capitalized",
    [CODE] = "code",
};

static bool supports(const TSLanguage *grammar) {
    TSParser *parser = ts_parser_new();
    bool supported = ts_parser_set_language(parser, grammar);
    ts_parser_delete(parser);

    return supported;
}

static TSQuery *compile_rules(const Language *language) {
    size_t length;
    char *text = language_read_rules(language, &length);

    if (!text) {
        return NULL;
    }

    uint32_t mistake = 0;
    TSQueryError error;
    TSQuery *rules = ts_query_new(language->grammar, text, (uint32_t)length, &mistake, &error);

    if (!rules) {
        size_t line = 1;

        for (size_t i = 0; i < mistake && i < length; i++) {
            line += text[i] == '\n';
        }

        char problem[80];
        snprintf(problem, sizeof problem, "highlights.scm has a mistake on line %zu.", line);
        language_report(language, problem);
    }

    free(text);

    return rules;
}

// The names that grammars use for the same kinds.
static const struct {
    const char *name;
    Kind kind;
} other_names[] = {
    {"variable", KIND_TEXT},
    {"property", KIND_TEXT},
    {"embedded", KIND_TEXT},
    {"escape", KIND_STRING},
    {"character", KIND_STRING},
    {"float", KIND_NUMBER},
    {"boolean", KIND_CONSTANT},
    {"constructor", KIND_TYPE},
    {"tag", KIND_TYPE},
    {"delimiter", KIND_PUNCTUATION},
};

static int kind_named(const char *name) {
    // A name such as function.method narrows down the one before the dot.
    size_t length = strcspn(name, ".");

    for (int kind = KIND_TEXT; kind < NO_KIND; kind++) {
        if (strncmp(name, kind_names[kind], length) == 0 && !kind_names[kind][length]) {
            return kind;
        }
    }

    for (size_t i = 0; i < sizeof other_names / sizeof *other_names; i++) {
        if (strncmp(name, other_names[i].name, length) == 0 && !other_names[i].name[length]) {
            return (int)other_names[i].kind;
        }
    }

    return NO_KIND;
}

static void find_kinds(Language *language) {
    uint32_t count = ts_query_capture_count(language->rules);
    language->kinds = allocate(count);

    for (uint32_t i = 0; i < count; i++) {
        uint32_t length;
        language->kinds[i] = (unsigned char)kind_named(ts_query_capture_name_for_id(language->rules, i, &length));
    }
}

// Tree-sitter leaves conditions such as #match? to Swan, which has none. Without its condition a rule would
// colour far too much, so it isn't used at all.
static void disable_conditional_rules(TSQuery *rules) {
    for (uint32_t i = 0; i < ts_query_pattern_count(rules); i++) {
        uint32_t count;
        const TSQueryPredicateStep *steps = ts_query_predicates_for_pattern(rules, i, &count);

        for (uint32_t j = 0; j < count; j++) {
            bool first = j == 0 || steps[j - 1].type == TSQueryPredicateStepTypeDone;

            if (first && steps[j].type == TSQueryPredicateStepTypeString) {
                uint32_t length;
                const char *name = ts_query_string_value_for_id(rules, steps[j].value_id, &length);

                if (length > 0 && name[length - 1] == '?') {
                    ts_query_disable_pattern(rules, i);
                    break;
                }
            }
        }
    }
}

bool prepare_language(Language *language) {
    if (language->prepared || !language->installed) {
        return language->rules;
    }

    language->prepared = true;
    language->grammar = language_load_grammar(language);

    if (!language->grammar) {
        return false;
    }

    if (!supports(language->grammar)) {
        language_report(language, "The parser was made for another version of Tree-sitter.");
        return false;
    }

    language->rules = compile_rules(language);

    if (language->rules) {
        disable_conditional_rules(language->rules);
        find_kinds(language);
    }

    return language->rules;
}
