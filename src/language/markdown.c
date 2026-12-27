#include "markdown.h"

#include "editor/text/allocate.h"

#include <string.h>

enum { TAB_WIDTH = 4, CODE_INDENT = 4 };

typedef enum {
    BLOCK_HEADING,
    BLOCK_PARAGRAPH,
    BLOCK_ITEM,
    BLOCK_CODE,
    BLOCK_RULE,
} BlockKind;

typedef struct {
    BlockKind kind;
    const char *start;
    const char *end;
    size_t indent;
    const char *marker; // Of an item, up to its text.
    bool named;         // Says which language the code is in.
    bool apart;         // An empty line comes before it.
} Block;

typedef struct {
    Block *items;
    size_t count;
    size_t capacity;
} Blocks;

typedef struct {
    const char *begin;
    const char *start; // After the indent.
    const char *end;
    const char *next;
    size_t indent;
} Line;

static Block *add_block(Blocks *blocks, Block block) {
    if (blocks->count == blocks->capacity) {
        blocks->capacity = blocks->capacity ? blocks->capacity * 2 : 16;
        blocks->items = reallocate(blocks->items, blocks->capacity * sizeof *blocks->items);
    }

    blocks->items[blocks->count] = block;

    return &blocks->items[blocks->count++];
}

static Line line_at(const char *text) {
    size_t length = strcspn(text, "\n");
    Line line = {text, text, text + length, text + length + (text[length] == '\n'), 0};

    if (line.end > line.start && line.end[-1] == '\r') {
        line.end--;
    }

    for (; line.start < line.end && (*line.start == ' ' || *line.start == '\t'); line.start++) {
        line.indent += *line.start == '\t' ? TAB_WIDTH - line.indent % TAB_WIDTH : 1;
    }

    return line;
}

static size_t run_length(const char *start, const char *end, char byte) {
    size_t length = 0;

    while (start + length < end && start[length] == byte) {
        length++;
    }

    return length;
}

static bool is_space(char byte) {
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r';
}

static bool is_letter(char byte) {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
}

static bool is_digit(char byte) {
    return byte >= '0' && byte <= '9';
}

static size_t fence_length(Line line) {
    char mark = line.start < line.end ? *line.start : 0;
    size_t length = mark == '`' || mark == '~' ? run_length(line.start, line.end, mark) : 0;
    bool inline_code = mark == '`' && memchr(line.start + length, '`', (size_t)(line.end - line.start) - length);

    return length >= 3 && !inline_code ? length : 0;
}

static size_t heading_length(Line line) {
    size_t length = run_length(line.start, line.end, '#');
    bool ends = line.start + length == line.end || is_space(line.start[length]);

    return length <= 6 && ends ? length : 0;
}

static bool is_rule(Line line) {
    size_t count = 0;

    for (const char *byte = line.start; byte < line.end; byte++) {
        if (*byte == *line.start && strchr("-*_", *byte)) {
            count++;
        } else if (!is_space(*byte)) {
            return false;
        }
    }

    return count >= 3;
}

static size_t marker_length(Line line) {
    size_t digits = 0;

    while (line.start + digits < line.end && is_digit(line.start[digits])) {
        digits++;
    }

    const char *mark = line.start + digits;

    if (mark == line.end || !strchr(digits ? ".)" : "-*+", *mark) || (mark + 1 < line.end && !is_space(mark[1]))) {
        return 0;
    }

    return digits + 1;
}

// Returns the text after it.
static const char *add_fenced(Blocks *blocks, Line opening, size_t length) {
    bool named = false;

    for (const char *byte = opening.start + length; byte < opening.end; byte++) {
        named |= !is_space(*byte);
    }

    const char *start = opening.next;
    const char *end = start;
    const char *rest = start;

    while (*rest) {
        Line line = line_at(rest);
        rest = line.next;
        size_t closing = run_length(line.start, line.end, *opening.start);

        if (closing >= length && line.start + closing + run_length(line.start + closing, line.end, ' ') == line.end) {
            break;
        }

        end = line.end;
    }

    if (end > start) {
        add_block(blocks, (Block){BLOCK_CODE, start, end, opening.indent, NULL, named, true});
    }

    return rest;
}

static Blocks find_blocks(const char *text) {
    Blocks blocks = {0};
    bool apart = true;
    bool in_text = false; // The line before it was text that can go on.

    while (*text) {
        Line line = line_at(text);
        size_t length;
        Block *last = blocks.count ? &blocks.items[blocks.count - 1] : NULL;
        text = line.next;

        if (line.start == line.end) {
            apart = true;
            in_text = false;
            continue;
        }

        bool after_item = last && last->kind == BLOCK_ITEM;

        if (line.indent >= CODE_INDENT && !in_text && !after_item) {
            if (last && last->kind == BLOCK_CODE && last->indent == CODE_INDENT && !last->named) {
                last->end = line.end;
            } else {
                add_block(&blocks, (Block){BLOCK_CODE, line.begin, line.end, CODE_INDENT, NULL, false, true});
            }

            apart = true;
            continue;
        }

        if ((length = fence_length(line))) {
            text = add_fenced(&blocks, line, length);
            apart = true;
            in_text = false;
        } else if ((length = heading_length(line))) {
            add_block(&blocks, (Block){BLOCK_HEADING, line.start + length, line.end, 0, NULL, false, apart});
            apart = false;
            in_text = false;
        } else if (is_rule(line)) {
            add_block(&blocks, (Block){.kind = BLOCK_RULE, .start = line.start, .end = line.end, .apart = true});
            apart = true;
            in_text = false;
        } else if ((length = marker_length(line))) {
            const char *start = line.start + length;
            add_block(&blocks, (Block){BLOCK_ITEM, start, line.end, line.indent, line.start, false, apart});
            apart = false;
            in_text = true;
        } else if (in_text) {
            last->end = line.end;
        } else {
            add_block(&blocks, (Block){.kind = BLOCK_PARAGRAPH, .start = line.start, .end = line.end, .apart = apart});
            apart = false;
            in_text = true;
        }
    }

    return blocks;
}

// The length of a label such as "Type:", or 0.
static size_t label_length(const char *start, const char *end) {
    size_t length = 0;

    while (start + length < end && is_letter(start[length])) {
        length++;
    }

    bool ends = start + length < end && start[length] == ':' &&
                (start + length + 1 == end || is_space(start[length + 1]));

    return length > 0 && ends ? length + 1 : 0;
}

static bool begins_details(const Block *block) {
    static const char arrow[] = "→ ";
    const char *start = block->start;
    bool points = (size_t)(block->end - start) >= strlen(arrow) && memcmp(start, arrow, strlen(arrow)) == 0;

    return block->kind == BLOCK_PARAGRAPH && (points || label_length(start, block->end) > 0);
}

static void append(Blocks *blocks, const Block *items, size_t count) {
    for (size_t i = 0; i < count; i++) {
        Block *added = add_block(blocks, items[i]);
        added->apart |= i == 0;
    }
}

// clangd writes a heading, details, the documentation and then the code, with rules between them. The code says the
// most, so it goes to the top and the details to the end. Other answers keep their order.
static void put_code_first(Blocks *blocks) {
    const Block *items = blocks->items;
    size_t count = blocks->count;
    size_t header = 0;

    if (count < 3 || items[0].kind != BLOCK_HEADING || items[count - 1].kind != BLOCK_CODE ||
        items[count - 2].kind != BLOCK_RULE) {
        return;
    }

    while (items[header].kind != BLOCK_RULE) {
        header++;
    }

    size_t start = header + 1 < count - 1 ? header + 1 : header;
    size_t end = count - 2;
    size_t documentation = start;

    while (documentation < end && begins_details(&items[documentation])) {
        documentation++;

        while (documentation < end && items[documentation].kind == BLOCK_ITEM && !items[documentation].apart) {
            documentation++;
        }
    }

    Blocks sorted = {0};
    append(&sorted, items, header);
    append(&sorted, items + count - 1, 1);
    append(&sorted, items + documentation, end - documentation);
    append(&sorted, items + start, documentation - start);
    free(blocks->items);
    *blocks = sorted;
}

static bool is_punctuation(char byte) {
    return byte > ' ' && byte < 0x7F && !is_letter(byte) && !is_digit(byte);
}

static const char *find_run(const char *start, const char *end, char byte, size_t length) {
    while (start < end) {
        size_t found = run_length(start, end, byte);

        if (found == length) {
            return start;
        }

        start += found ? found : 1;
    }

    return NULL;
}

// Where the ** that ends the bold text is.
static const char *find_bold_end(const char *start, const char *end) {
    if (start == end || is_space(*start)) {
        return NULL;
    }

    for (const char *byte = start + 1; byte + 1 < end; byte++) {
        if (byte[0] == '*' && byte[1] == '*' && !is_space(byte[-1])) {
            return byte;
        }
    }

    return NULL;
}

static size_t add_entity(Note *note, const char *start, const char *end, unsigned look) {
    static const char *const entities[][2] = {
        {"&lt;", "<"}, {"&gt;", ">"}, {"&amp;", "&"}, {"&quot;", "\""}, {"&nbsp;", " "},
    };

    for (size_t i = 0; i < sizeof entities / sizeof *entities; i++) {
        size_t length = strlen(entities[i][0]);

        if ((size_t)(end - start) >= length && memcmp(start, entities[i][0], length) == 0) {
            note_add(note, entities[i][1], 1, look);
            return length;
        }
    }

    return 0;
}

static bool ends_with(const Note *note, size_t from, const char *ending) {
    size_t length = strlen(ending);

    return note->length - from >= length && memcmp(note->text + note->length - length, ending, length) == 0;
}

// What a bullet, a label or an arrow points at, and not code in the middle of a sentence.
static bool is_value(const Note *note, size_t line_start, const char *after, const char *end) {
    while (after < end && (*after == ' ' || *after == '\\')) {
        after++;
    }

    return (after == end || *after == '\n') &&
           (note->length == line_start || ends_with(note, line_start, ": ") || ends_with(note, line_start, "→ "));
}

static void add_value(Note *note, const char *start, size_t length, Language *language) {
    // clang adds what a type stands for, and that isn't code.
    static const char other_name[] = " (aka ";
    size_t size = strlen(other_name);
    size_t code = 0;

    while (code < length && (length - code < size || memcmp(start + code, other_name, size) != 0)) {
        code++;
    }

    note_add_code(note, start, code, 0, language);
    note_add(note, start + code, length - code, LOOK_MUTED);
}

static void add_inline_code(Note *note, const char *start, const char *end, unsigned look, bool value,
                            Language *language) {
    size_t length = (size_t)(end - start);
    char *code = allocate(length);

    for (size_t i = 0; i < length; i++) {
        code[i] = is_space(start[i]) ? ' ' : start[i];
    }

    bool padded = length > 2 && code[0] == ' ' && code[length - 1] == ' ';
    const char *text = code + padded;
    length -= 2 * (size_t)padded;

    if (value) {
        add_value(note, text, length, language);
    } else {
        note_add(note, text, length, look | LOOK_BOX);
    }

    free(code);
}

typedef struct {
    unsigned look;
    bool heading;
    Language *language;
} Style;

// Returns the text after the line break, which is a space in the note unless it was meant as one.
static const char *add_line_break(Note *note, const char *start, const char *byte, const char *end, unsigned look,
                                  size_t *line_start) {
    bool hard = byte > start && (byte[-1] == '\\' || (byte - start > 1 && byte[-1] == ' ' && byte[-2] == ' '));
    const char *next = byte + 1;

    while (next < end && (*next == ' ' || *next == '\t')) {
        next++;
    }

    // The rows of a table and a quotation stay apart.
    hard |= next < end && (*next == '|' || *next == '>');

    while (note->length > *line_start && note->text[note->length - 1] == ' ') {
        note->length--;
    }

    note_add(note, hard ? "\n" : " ", 1, look);
    *line_start = hard ? note->length : *line_start;

    return next;
}

static void add_text(Note *note, const char *start, const char *end, Style style) {
    size_t line_start = note->length;
    const char *bold_end = NULL;

    while (start < end && is_space(*start)) {
        start++;
    }

    while (end > start && is_space(end[-1])) {
        end--;
    }

    for (const char *byte = start; byte < end;) {
        unsigned look = style.look | (bold_end ? LOOK_BOLD : 0);
        size_t length = note->length == line_start && !style.heading ? label_length(byte, end) : 0;
        const char *closing;

        if (length > 0) {
            note_add(note, byte, length, look | LOOK_MUTED);
            byte += length;
        } else if (byte == bold_end) {
            bold_end = NULL;
            byte += 2;
        } else if (*byte == '\r' && byte + 1 < end && byte[1] == '\n') {
            byte++;
        } else if (*byte == '\n') {
            byte = add_line_break(note, start, byte, end, look, &line_start);
        } else if (*byte == '\\' && byte + 1 < end && byte[1] == '\n') {
            byte++;
        } else if (*byte == '\\' && byte + 1 < end && is_punctuation(byte[1])) {
            note_add(note, byte + 1, 1, look);
            byte += 2;
        } else if (*byte == '`') {
            length = run_length(byte, end, '`');
            closing = find_run(byte + length, end, '`', length);

            if (closing) {
                bool value = !style.heading && is_value(note, line_start, closing + length, end);
                add_inline_code(note, byte + length, closing, style.look & ~(unsigned)LOOK_BOLD, value, style.language);
                byte = closing + length;
            } else {
                note_add(note, byte, length, look);
                byte += length;
            }
        } else if (!bold_end && end - byte > 2 && byte[0] == '*' && byte[1] == '*' &&
                   (closing = find_bold_end(byte + 2, end))) {
            bold_end = closing;
            byte += 2;
        } else if (*byte == '&' && (length = add_entity(note, byte, end, look))) {
            byte += length;
        } else {
            note_add(note, byte, 1, look);
            byte++;
        }
    }
}

static void add_code(Note *note, const Block *block, Language *language) {
    size_t capacity = (size_t)(block->end - block->start);
    char *code = allocate(capacity);
    size_t length = 0;

    for (const char *rest = block->start; rest < block->end;) {
        size_t indent = 0;

        while (indent < block->indent && rest < block->end && (*rest == ' ' || *rest == '\t')) {
            indent += *rest++ == '\t' ? TAB_WIDTH : 1;
        }

        while (rest < block->end) {
            char byte = *rest++;

            if (byte != '\r') {
                code[length++] = byte;
            }

            if (byte == '\n') {
                break;
            }
        }
    }

    note_add_code(note, code, length, LOOK_BLOCK, block->named ? language : NULL);
    free(code);
}

static void add_item(Note *note, const Block *block, Language *language) {
    for (size_t i = 0; i < block->indent; i++) {
        note_add(note, " ", 1, 0);
    }

    if (is_digit(*block->marker)) {
        note_add(note, block->marker, (size_t)(block->start - block->marker), 0);
    } else {
        note_add(note, "•", strlen("•"), LOOK_MUTED);
    }

    note_add(note, " ", 1, 0);
    add_text(note, block->start, block->end, (Style){.language = language});
}

void add_markdown(Note *note, const char *text, Language *language) {
    Blocks blocks = find_blocks(text);
    put_code_first(&blocks);

    for (size_t i = 0; i < blocks.count; i++) {
        const Block *block = &blocks.items[i];
        const Block *before = i > 0 ? block - 1 : NULL;

        if (before) {
            bool ruled = block->kind == BLOCK_RULE || before->kind == BLOCK_RULE;
            // A rule is an empty line, and its line break has the look.
            note_add(note, "\n\n", block->apart && !ruled ? 2 : 1, before->kind == BLOCK_RULE ? LOOK_RULE : 0);
        }

        switch (block->kind) {
        case BLOCK_HEADING:
            add_text(note, block->start, block->end, (Style){LOOK_BOLD, true, language});
            break;
        case BLOCK_PARAGRAPH: {
            bool subtitle = before && before->kind == BLOCK_HEADING && !block->apart;
            add_text(note, block->start, block->end, (Style){subtitle ? LOOK_MUTED : 0, subtitle, language});
            break;
        }
        case BLOCK_ITEM:
            add_item(note, block, language);
            break;
        case BLOCK_CODE:
            add_code(note, block, language);
            break;
        case BLOCK_RULE:
            break;
        }
    }

    free(blocks.items);
}
