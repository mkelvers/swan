#include "syntax/languages.h"
#include "test.h"

#include <stdbool.h>
#include <tree_sitter/api.h>

static int report_errors(const char *path, TSNode node) {
    if (ts_node_is_error(node) || ts_node_is_missing(node)) {
        TSPoint start = ts_node_start_point(node);
        fprintf(stderr, "%s:%u:%u: %s\n", path, start.row + 1, start.column + 1,
                ts_node_is_missing(node) ? "something is missing" : "can't parse this");

        return 1;
    }

    int errors = 0;

    for (uint32_t i = 0; ts_node_has_error(node) && i < ts_node_child_count(node); i++) {
        errors += report_errors(path, ts_node_child(node, i));
    }

    return errors;
}

static int count_errors(TSParser *parser, const char *path, const char *text, size_t length) {
    TSTree *tree = ts_parser_parse_string(parser, NULL, text, (uint32_t)length);
    CHECK(tree);
    TSNode root = ts_tree_root_node(tree);
    int errors = report_errors(path, root);
    CHECK((errors > 0) == ts_node_has_error(root));
    ts_tree_delete(tree);

    return errors;
}

static int count_file_errors(TSParser *parser, const char *path) {
    FILE *file = fopen(path, "rb");
    CHECK(file && fseek(file, 0, SEEK_END) == 0);
    long length = ftell(file);
    CHECK(length > 0 && fseek(file, 0, SEEK_SET) == 0);
    char *text = malloc((size_t)length);
    CHECK(text && fread(text, 1, (size_t)length, file) == (size_t)length);
    fclose(file);
    int errors = count_errors(parser, path, text, (size_t)length);
    free(text);

    return errors;
}

int main(int count, char **paths) {
    CHECK(count > 1);
    TSParser *parser = ts_parser_new();
    int errors = 0;

    for (int i = 1; i < count; i++) {
        CHECK(language_for(paths[i]) && ts_parser_set_language(parser, language_for(paths[i])->grammar()));
        errors += count_file_errors(parser, paths[i]);
    }

    ts_parser_delete(parser);
    CHECK(errors == 0);
    printf("grammars: passed, %d files\n", count - 1);
}
