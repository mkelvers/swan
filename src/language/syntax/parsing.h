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
    size_t hole_start; // The parser counts these bytes, but the text doesn't have them.
    size_t hole_end;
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
    // The counts of the short code when it was made.
    size_t arrived;
    size_t added;
    size_t since; // Or SIZE_MAX if it has none.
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

// That of all files together, so that many open ones take no more memory than one.
typedef struct {
    ShortCode *lists[SHORT_CODE_LISTS]; // By their text.
    ShortCode *newest; // The one used last.
    ShortCode *oldest;
    size_t bytes;
    size_t added; // Also what is forgotten again.
    // Each use is counted, so that these tell whether a block still has all that it needs.
    size_t uses;
    size_t forgotten; // Everything up to this use.
    size_t arrived; // From the background.
    size_t shown; // The use after which this frame needs everything, and that of the one before.
    size_t shown_before;
    bool missing; // From what was looked up last.
    bool needed; // Without waiting for the background.
    bool can_wait; // As the background has it already, or its colours are known.
} KeptCode;

extern KeptCode kept;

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
    Syntax *around; // Of the file that this is a part of, or NULL.
    int depth;
    Part parts[PART_LIMIT];
    size_t part_count;
    Block *blocks; // A ring of BLOCK_LIMIT, from the oldest on. A part has none.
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
TSPoint point_at(const Buffer *text, size_t offset);
void edit_tree(TSTree *tree, const Buffer *before, const Buffer *after, Change change);
const Buffer *newest_text(const Syntax *syntax);
// The tree is of the text before. It isn't moved if much was removed, as that would take long, but keeps that text with a
// gap in it. Returns false if the texts are the same.
bool follow_text(Syntax *syntax, const Buffer *before, const Buffer *after);
// Moves the tree along with a small edit away from the gap, so that all other colours stay. Returns false if it can't.
bool edit_beside_gap(Syntax *syntax, const Buffer *text);
// Code that is a part of another text, whose colours are looked up again once it is parsed.
Syntax *open_code(Syntax *around, const Language *language, const Buffer *text, int depth);
// Returns NULL while it is parsed in the background. Delete it afterwards.
TSTree *tree_of_short_code(Syntax *syntax, const Language *language, TSNode node, size_t start);
// Keeps what was used since then, as it is in sight.
void show_short_code(size_t since);
