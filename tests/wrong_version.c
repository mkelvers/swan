// What a parser for a Tree-sitter far in the future would look like. The version comes first.
const void *tree_sitter_wrong_version(void) {
    static const unsigned grammar[256] = {99};

    return grammar;
}

const void *tree_sitter_empty(void) {
    return 0;
}
