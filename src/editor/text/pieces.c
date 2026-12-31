#include "pieces.h"

#include "allocate.h"

uint32_t count_newlines(const char *text, size_t length) {
    enum { BLOCK = 128 };
    uint32_t count = 0;
    size_t i = 0;

    // The count of a block fits in a byte, and with bytes the compiler can count many of them at once.
    for (; i + BLOCK <= length; i += BLOCK) {
        uint8_t found = 0;

        for (size_t j = 0; j < BLOCK; j++) {
            found += text[i + j] == '\n';
        }

        count += found;
    }

    for (; i < length; i++) {
        count += text[i] == '\n';
    }

    return count;
}

Node *retain_pieces(Node *node) {
    if (node) {
        node->owners++;
    }

    return node;
}

void release_pieces(Node *node) {
    if (!node || --node->owners > 0) {
        return;
    }

    release_pieces(node->left);
    release_pieces(node->right);
    free(node);
}

Node *new_piece(const char *text, size_t length, uint32_t newlines) {
    Node *node = allocate(sizeof *node);
    *node = (Node){.text = text, .length = (uint32_t)length, .newlines = newlines, .owners = 1};
    update_node(node);

    return node;
}

Node *own_piece(Node *node) {
    if (node->owners == 1) {
        return node;
    }

    Node *copy = allocate(sizeof *copy);
    *copy = *node;
    copy->owners = 1;
    retain_pieces(copy->left);
    retain_pieces(copy->right);
    node->owners--;

    return copy;
}

static uint32_t next_random(void) {
    static uint32_t state = 2463534242u;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;

    return state;
}

Node *merge_pieces(Node *left, Node *right) {
    if (!left) {
        return right;
    }

    if (!right) {
        return left;
    }

    uint32_t total = left->pieces + right->pieces;

    if (next_random() % total < left->pieces) {
        left = own_piece(left);
        left->right = merge_pieces(left->right, right);
        update_node(left);
        return left;
    }

    right = own_piece(right);
    right->left = merge_pieces(left, right->left);
    update_node(right);

    return right;
}

void split_pieces(Node *node, size_t offset, Node **left, Node **right) {
    if (!node) {
        *left = NULL;
        *right = NULL;
        return;
    }

    node = own_piece(node);
    size_t before = length_of(node->left);

    if (offset <= before) {
        split_pieces(node->left, offset, left, &node->left);
        update_node(node);
        *right = node;
        return;
    }

    if (offset >= before + node->length) {
        split_pieces(node->right, offset - before - node->length, &node->right, right);
        update_node(node);
        *left = node;
        return;
    }

    size_t kept = offset - before;
    size_t moved = node->length - kept;
    uint32_t moved_newlines;

    if (moved < kept) {
        moved_newlines = count_newlines(node->text + kept, moved);
    } else {
        moved_newlines = node->newlines - count_newlines(node->text, kept);
    }

    *right = merge_pieces(new_piece(node->text + kept, moved, moved_newlines), node->right);
    node->right = NULL;
    node->length = (uint32_t)kept;
    node->newlines -= moved_newlines;
    update_node(node);
    *left = node;
}

Node *build_pieces(const char *text, size_t length) {
    if (length == 0) {
        return NULL;
    }

    size_t pieces = (length + PIECE_LIMIT - 1) / PIECE_LIMIT;
    size_t start = pieces / 2 * PIECE_LIMIT;
    size_t piece = length - start < PIECE_LIMIT ? length - start : PIECE_LIMIT;

    Node *node = new_piece(text + start, piece, count_newlines(text + start, piece));
    node->left = build_pieces(text, start);
    node->right = build_pieces(text + start + piece, length - start - piece);
    update_node(node);

    return node;
}
