#include "rules.h"

#include "editor/text/allocate.h"
#include "platform/platform.h"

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
    [LANGUAGE_NAME] = "language",
};

static bool supports(const TSLanguage *grammar) {
    TSParser *parser = ts_parser_new();
    bool supported = ts_parser_set_language(parser, grammar);
    ts_parser_delete(parser);

    return supported;
}

static TSQuery *compile_rules(const Language *language, const TSLanguage *grammar, char problem[ERROR_LIMIT]) {
    size_t length;
    char *text = language_read_rules(language, &length, problem);

    if (!text) {
        return NULL;
    }

    uint32_t mistake = 0;
    TSQueryError error;
    TSQuery *rules = ts_query_new(grammar, text, (uint32_t)length, &mistake, &error);

    if (!rules) {
        size_t line = 1;

        for (size_t i = 0; i < mistake && i < length; i++) {
            line += text[i] == '\n';
        }

        snprintf(problem, ERROR_LIMIT, "highlights.scm has a mistake on line %zu.", line);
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

static unsigned char *find_kinds(const TSQuery *rules) {
    uint32_t count = ts_query_capture_count(rules);
    unsigned char *kinds = allocate(count);

    for (uint32_t i = 0; i < count; i++) {
        uint32_t length;
        kinds[i] = (unsigned char)kind_named(ts_query_capture_name_for_id(rules, i, &length));
    }

    return kinds;
}

static bool is_named(const TSQuery *rules, TSQueryPredicateStep step, const char *wanted) {
    uint32_t length;

    return step.type == TSQueryPredicateStepTypeString &&
           strcmp(ts_query_string_value_for_id(rules, step.value_id, &length), wanted) == 0;
}

static bool is_condition(const TSQuery *rules, TSQueryPredicateStep step) {
    uint32_t length = 0;
    const char *name = step.type == TSQueryPredicateStepTypeString
                           ? ts_query_string_value_for_id(rules, step.value_id, &length)
                           : NULL;

    return length > 0 && name[length - 1] == '?';
}

// Those that compare a part of the code with one text, or with several.
static bool can_check(const TSQuery *rules, const TSQueryPredicateStep *steps, uint32_t count) {
    bool one = is_named(rules, steps[0], "eq?") || is_named(rules, steps[0], "not-eq?");
    bool several = is_named(rules, steps[0], "any-of?") || is_named(rules, steps[0], "not-any-of?");

    if (!(one ? count == 3 : several && count > 2) || steps[1].type != TSQueryPredicateStepTypeCapture) {
        return false;
    }

    for (uint32_t i = 2; i < count; i++) {
        if (steps[i].type != TSQueryPredicateStepTypeString) {
            return false;
        }
    }

    return true;
}

static uint32_t steps_until_done(const TSQueryPredicateStep *steps, uint32_t count) {
    uint32_t length = 0;

    while (length < count && steps[length].type != TSQueryPredicateStepTypeDone) {
        length++;
    }

    return length;
}

// Tree-sitter leaves conditions such as #match? to Swan, which has only a few. Without its condition a rule would
// colour far too much, so it isn't used at all.
static void disable_unknown_conditions(TSQuery *rules) {
    for (uint32_t i = 0; i < ts_query_pattern_count(rules); i++) {
        uint32_t count;
        const TSQueryPredicateStep *steps = ts_query_predicates_for_pattern(rules, i, &count);

        for (uint32_t j = 0; j < count;) {
            uint32_t length = steps_until_done(steps + j, count - j);

            if (length > 0 && is_condition(rules, steps[j]) && !can_check(rules, steps + j, length)) {
                ts_query_disable_pattern(rules, i);
                break;
            }

            j += length + 1;
        }
    }
}

static bool has_text(const Buffer *text, size_t start, size_t end, const char *wanted, size_t length) {
    char part[64];

    if (end - start != length) {
        return false;
    }

    for (size_t done = 0; done < length;) {
        size_t size = length - done < sizeof part ? length - done : sizeof part;

        if (buffer_read(text, start + done, size, part) != size || memcmp(part, wanted + done, size) != 0) {
            return false;
        }

        done += size;
    }

    return true;
}

static bool is_any_of(const TSQuery *rules, const TSQueryPredicateStep *texts, uint32_t count, const Buffer *text,
                      size_t start, size_t end) {
    for (uint32_t i = 0; i < count; i++) {
        uint32_t length;
        const char *wanted = ts_query_string_value_for_id(rules, texts[i].value_id, &length);

        if (has_text(text, start, end, wanted, length)) {
            return true;
        }
    }

    return false;
}

bool conditions_hold(const TSQuery *rules, const TSQueryMatch *match, const Buffer *text, size_t base) {
    uint32_t count;
    const TSQueryPredicateStep *steps = ts_query_predicates_for_pattern(rules, match->pattern_index, &count);

    for (uint32_t i = 0; i < count;) {
        uint32_t length = steps_until_done(steps + i, count - i);
        bool condition = length > 0 && is_condition(rules, steps[i]);
        bool wanted = condition && (is_named(rules, steps[i], "eq?") || is_named(rules, steps[i], "any-of?"));

        for (uint16_t j = 0; condition && j < match->capture_count; j++) {
            TSNode node = match->captures[j].node;

            if (match->captures[j].index == steps[i + 1].value_id &&
                is_any_of(rules, steps + i + 2, length - 2, text, base + ts_node_start_byte(node),
                          base + ts_node_end_byte(node)) != wanted) {
                return false;
            }
        }

        i += length + 1;
    }

    return true;
}

const Language *language_of_code(const Language *around, const TSQueryMatch *match, uint32_t capture,
                                 const Buffer *text, size_t base) {
    uint32_t length;
    const char *dot = strchr(ts_query_capture_name_for_id(around->rules, capture, &length), '.');
    Language *language = dot ? language_called(dot + 1) : NULL;

    if (dot) {
        return language && prepare_language(language) ? language : NULL;
    }

    for (uint16_t i = 0; i < match->capture_count; i++) {
        if (around->kinds[match->captures[i].index] == LANGUAGE_NAME) {
            char name[32] = {0};
            size_t start = base + ts_node_start_byte(match->captures[i].node);
            size_t size = base + ts_node_end_byte(match->captures[i].node) - start;

            if (size >= sizeof name) {
                return NULL;
            }

            buffer_read(text, start, size, name);

            for (size_t j = 0; j < size; j++) {
                name[j] = name[j] >= 'A' && name[j] <= 'Z' ? (char)(name[j] + ('a' - 'A')) : name[j];
            }

            language = language_called(name);

            return language && prepare_language(language) ? language : NULL;
        }
    }

    return around;
}

typedef struct Prepared {
    const TSLanguage *grammar;
    TSQuery *rules;
    unsigned char *kinds;
    char problem[ERROR_LIMIT]; // Empty if there is none.
} Prepared;

static Prepared *prepare(const Language *language) {
    Prepared *made = allocate(sizeof *made);
    *made = (Prepared){0};
    made->grammar = language_load_grammar(language, made->problem);

    if (made->grammar && !supports(made->grammar)) {
        snprintf(made->problem, ERROR_LIMIT, "The parser was made for another version of Tree-sitter.");
    } else if (made->grammar) {
        made->rules = compile_rules(language, made->grammar, made->problem);
    }

    if (made->rules) {
        disable_unknown_conditions(made->rules);
        made->kinds = find_kinds(made->rules);
    }

    return made;
}

static void prepare_early(void *context) {
    Language *language = context;

    if (!atomic_load(&language->prepared)) {
        atomic_store(&language->ahead, prepare(language));
    }
}

static void drop_if_late(void *context) {
    Language *language = context;
    Prepared *late = atomic_load(&language->prepared) ? atomic_exchange(&language->ahead, NULL) : NULL;

    if (late && late->rules) {
        ts_query_delete(late->rules);
        free(late->kinds);
    }

    free(late);
}

void prepare_ahead(Language *language) {
    if (language->installed) {
        platform_background(prepare_early, drop_if_late, language);
    }
}

bool prepare_language(Language *language) {
    if (atomic_load(&language->prepared) || !language->installed) {
        return language->rules;
    }

    atomic_store(&language->prepared, true);
    Prepared *made = atomic_exchange(&language->ahead, NULL);
    made = made ? made : prepare(language);
    language->grammar = made->grammar;
    language->rules = made->rules;
    language->kinds = made->kinds;

    if (made->problem[0]) {
        language_report(language, made->problem);
    }

    free(made);

    return language->rules;
}
