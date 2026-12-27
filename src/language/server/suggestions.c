#include "suggestions.h"

#include "editor/text/allocate.h"

#include <string.h>

typedef enum {
    MATCH_NONE,
    MATCH_LETTERS,
    MATCH_START,
    MATCH_EXACT_START,
} Match;

typedef struct {
    const Suggestion *suggestion;
    size_t index;
    Match match;
} Candidate;

static char lower(char letter) {
    return letter >= 'A' && letter <= 'Z' ? (char)(letter + ('a' - 'A')) : letter;
}

static bool begins_word(const char *text, size_t i) {
    return i == 0 || text[i - 1] == '_' || (lower(text[i]) != text[i] && lower(text[i - 1]) == text[i - 1]);
}

static bool has_letters(const char *text, const char *typed, size_t length) {
    size_t found = 0;

    for (size_t i = 0; text[i] && found < length; i++) {
        found += lower(text[i]) == lower(typed[found]) && (found > 0 || begins_word(text, i));
    }

    return found == length;
}

static Match match(const char *text, const char *typed, size_t length) {
    if (strncmp(text, typed, length) == 0) {
        return MATCH_EXACT_START;
    }

    size_t same = 0;

    while (same < length && text[same] && lower(text[same]) == lower(typed[same])) {
        same++;
    }

    return same == length ? MATCH_START : has_letters(text, typed, length) ? MATCH_LETTERS : MATCH_NONE;
}

static int by_match(const void *a, const void *b) {
    const Candidate *x = a;
    const Candidate *y = b;

    if (x->match != y->match) {
        return (int)y->match - (int)x->match;
    }

    int order = strcmp(x->suggestion->order, y->suggestion->order);

    return order ? order : (x->index > y->index) - (x->index < y->index);
}

void suggestions_filter(SuggestionList *list, const Suggestion *suggestions, size_t count, const char *typed,
                        size_t length, size_t rows) {
    Candidate *candidates = allocate(count * sizeof *candidates);
    suggestions_clear(list);

    for (size_t i = 0; i < count; i++) {
        // What was typed is a word, which begins after the quote.
        const char *filter = suggestions[i].filter + strspn(suggestions[i].filter, "\"'");
        Match found = match(filter, typed, length);

        if (found != MATCH_NONE) {
            candidates[list->count++] = (Candidate){&suggestions[i], i, found};
        }
    }

    qsort(candidates, list->count, sizeof *candidates, by_match);
    list->shown = allocate(list->count * sizeof *list->shown);

    for (size_t i = 0; i < list->count; i++) {
        list->shown[i] = candidates[i].index;
    }

    list->rows = list->count < rows ? list->count : rows;
    free(candidates);
}

static size_t moved(size_t from, long rows, size_t last) {
    if (rows < 0) {
        return from < (size_t)-rows ? 0 : from - (size_t)-rows;
    }

    return last - from < (size_t)rows ? last : from + (size_t)rows;
}

void suggestions_move(SuggestionList *list, long rows) {
    if (list->count == 0) {
        return;
    }

    size_t last = list->count - 1;
    bool around = rows == -1 ? list->selected == 0 : rows == 1 && list->selected == last;
    list->selected = around ? last - list->selected : moved(list->selected, rows, last);

    if (list->selected < list->top) {
        list->top = list->selected;
    } else if (list->selected >= list->top + list->rows) {
        list->top = list->selected - list->rows + 1;
    }
}

void suggestions_scroll(SuggestionList *list, long rows) {
    list->top = moved(list->top, rows, list->count - list->rows);
}

void suggestions_clear(SuggestionList *list) {
    free(list->shown);
    *list = (SuggestionList){0};
}
