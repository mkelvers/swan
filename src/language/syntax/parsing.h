#pragma once

#include "languages.h"
#include "syntax.h"

#include <stdatomic.h>
#include <tree_sitter/api.h>

#ifndef SYNTAX_LIMIT
#define SYNTAX_LIMIT ((size_t)64 * 1024 * 1024)
#endif

#ifndef BLOCK_BYTES
#define BLOCK_BYTES ((size_t)8 * 1024)
#endif

#define BLOCK_LINES 50
#define LONG_LINE_BYTES (BLOCK_BYTES / 2)
// Little more of a long line than what is in sight, because a tall screen can be full of them.
#define PIECE_BYTES (BLOCK_BYTES / 32)
#define BLOCKS_BYTES (BLOCK_BYTES * 64)

// As much as a large screen can be full of.
#define SHORT_CODE_BYTES (BLOCKS_BYTES / 2)

enum { BLOCK_LIMIT = 1024, PART_LIMIT = 16, DEPTH_LIMIT = 4, SHORT_CODE_LISTS = 256 };

typedef struct {
    Syntax *syntax; // NULL once the file is closed.
    TSParser *parser;
    TSTree *previous;
    TSTree *result;
    Buffer *moves_from; // The text of the previous tree, if that still has to be moved.
    Buffer *text;
    double deadline;
    atomic_bool cancelled;
    bool cut_short;
    size_t read_start;
    size_t read_end;
    char joined[4];
} Job;

typedef struct {
    size_t start;
    size_t end;
    unsigned char *kinds;
    bool colored; // As it should be. It can still wait for code to be parsed again, for the next edit.
    bool waiting;
    size_t arrived; // The file's count when it was made, and that of its uses.
    size_t since;
} Block;

typedef struct {
    size_t start;
    size_t end;
    uint32_t rule;
    int kind;
    int depth; // How much code it is inside of.
    const Language *language; // Of the code, if that is its kind.
} Match;

// Code in another language that is too long to be parsed while drawing.
typedef struct {
    Syntax *syntax;
    size_t start;
    size_t end;
    bool current; // Its text is that of the file.
} Part;

// Code in another language that isn't. It is found by its text, wherever that moves.
typedef struct ShortCode ShortCode;

struct Syntax {
    TSParser *parser;
    TSTree *tree;
    Buffer *text; // The one that the tree belongs to.
    Buffer *newest; // NULL if it is the same.
    Change gap; // From that text to the newest one, if they differ.
    Buffer *parsed; // The text that the tree was made from, before the edits since then.
    Job *job;
    const Language *language;
    TSQueryCursor *cursors[DEPTH_LIMIT]; // One for each depth, as the outer ones wait for those inside.
    TSParser *code_parser; // The other one may be busy in the background.
    Syntax *around; // Of the file that this is a part of, or NULL.
    int depth;
    Part parts[PART_LIMIT];
    size_t part_count;
    ShortCode *short_code[SHORT_CODE_LISTS]; // By their text.
    ShortCode *newest_code; // The one used last.
    ShortCode *oldest_code;
    size_t short_code_bytes;
    // The code of a file is counted as it is used, so that these tell whether a block still has all that it needs.
    size_t uses;
    size_t forgotten; // Everything up to this use.
    size_t arrived; // From the background.
    size_t frame;
    size_t shown; // The use after which that frame needs everything, and that of the one before.
    size_t shown_before;
    bool code_missing; // From what was looked up last.
    bool code_needed; // Without waiting for the background.
    Block blocks[BLOCK_LIMIT]; // A ring, from the oldest on.
    size_t oldest_block;
    size_t block_count;
    size_t block_bytes;
    size_t latest_block; // Counted from the oldest.
    Match *matches;
    size_t match_count;
    size_t match_capacity;
};

// Gives it a moment, and then goes on in the background.
void start_parsing(Syntax *syntax);
void stop_parsing(Syntax *syntax);
// Freeing the tree of a large file can take a quarter of a second.
void delete_tree(TSTree *tree);
void move_tree(TSTree *tree, const Buffer *before, const Buffer *after);
const Buffer *newest_text(const Syntax *syntax);
// The tree is of the text before. It isn't moved if much was removed, as that would take long, but keeps that text with a
// gap in it. Returns false if the texts are the same.
bool follow_text(Syntax *syntax, const Buffer *before, const Buffer *after);
// Moves the tree along with a small edit away from the gap, so that all other colours stay. Returns false if it can't.
bool edit_beside_gap(Syntax *syntax, const Buffer *text);
// Code that is a part of another text, whose colours are looked up again once it is parsed.
Syntax *open_code(Syntax *around, const Language *language, const Buffer *text, int depth);
// The outermost one, which keeps the short code for all.
Syntax *file_of(Syntax *syntax);
// Returns NULL while it is parsed in the background. Delete it afterwards.
TSTree *tree_of_short_code(Syntax *syntax, const Language *language, TSNode node, size_t start);
// Keeps what was used since then, as it is in sight.
void show_short_code(Syntax *syntax, size_t since);
void forget_short_code(Syntax *file);
