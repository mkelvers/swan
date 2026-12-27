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

enum { BLOCK_LIMIT = 64 };

typedef struct {
    Syntax *syntax; // NULL once the file is closed.
    TSParser *parser;
    TSTree *previous;
    TSTree *result;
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
} Block;

typedef struct {
    size_t start;
    size_t end;
    uint32_t rule;
    int kind;
} Match;

struct Syntax {
    TSParser *parser;
    TSTree *tree;
    Buffer *text;
    Job *job;
    const Language *language;
    TSQueryCursor *cursor;
    Syntax *before; // What has the colours until this one has a tree. NULL from then on.
    TSParser *code_parser; // The other one may be busy in the background.
    Block blocks[BLOCK_LIMIT];
    size_t block_count;
    size_t latest_block;
    Match *matches;
    size_t match_capacity;
};

// Gives it a moment, and then goes on in the background.
void start_parsing(Syntax *syntax);
void stop_parsing(Syntax *syntax);
// Freeing the tree of a large file can take a quarter of a second.
void delete_tree(TSTree *tree);
// Returns false if the texts are the same.
bool move_tree(TSTree *tree, const Buffer *before, const Buffer *after);
