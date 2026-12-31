#pragma once

#include "places.h"

#include <stdint.h>

#ifndef PIECE_LIMIT
#define PIECE_LIMIT ((size_t)16 * 1024)
#endif

typedef struct Node {
    struct Node *left;
    struct Node *right;
    const char *text;
    size_t total_length;
    size_t total_newlines;
    uint32_t length;
    uint32_t newlines;
    uint32_t pieces;
    uint32_t owners;
} Node;

typedef struct {
    char **blocks;
    size_t block_count;
    size_t block_capacity;
    char *tail;
    size_t tail_space;
    uint64_t versions;
    uint32_t owners;
} Storage;

struct Buffer {
    Node *root;
    Storage *storage;
    Places *places;
    uint64_t version;
};

static inline size_t length_of(const Node *node) {
    return node ? node->total_length : 0;
}

static inline size_t newlines_of(const Node *node) {
    return node ? node->total_newlines : 0;
}

static inline uint32_t pieces_of(const Node *node) {
    return node ? node->pieces : 0;
}

static inline void update_node(Node *node) {
    node->total_length = length_of(node->left) + node->length + length_of(node->right);
    node->total_newlines = newlines_of(node->left) + node->newlines + newlines_of(node->right);
    node->pieces = pieces_of(node->left) + 1 + pieces_of(node->right);
}

// In the header so that it is inlined, because every read of the text goes through it.
static inline const Node *find_piece(const Node *node, size_t offset, size_t *piece_start) {
    size_t base = 0;

    while (node) {
        size_t before = length_of(node->left);

        if (offset < base + before) {
            node = node->left;
        } else if (offset < base + before + node->length) {
            *piece_start = base + before;
            return node;
        } else {
            base += before + node->length;
            node = node->right;
        }
    }

    return NULL;
}

uint32_t count_newlines(const char *text, size_t length);
Node *new_piece(const char *text, size_t length, uint32_t newlines);
// Doesn't copy the text, which has to stay for as long as the pieces.
Node *build_pieces(const char *text, size_t length);
Node *retain_pieces(Node *node);
void release_pieces(Node *node);
// Returns a copy if the node has other owners.
Node *own_piece(Node *node);
Node *merge_pieces(Node *left, Node *right);
void split_pieces(Node *node, size_t offset, Node **left, Node **right);
