#include "options.h"

#include "editor/text/allocate.h"
#include "releases.h"

#include <string.h>
#include <tomlc17.h>

typedef struct {
    yyjson_mut_doc *message;
    const Language *language;
    const ServerCommand *command;
    const char *lone_file;
} Context;

#define LONE_FILE "lone_file"

// Takes the text. Returns NULL if it needs a place that isn't there.
static char *fill_in(char *text, const char *name, const char *place) {
    char mark[64];
    snprintf(mark, sizeof mark, "{%s}", name);

    if (!text || !strstr(text, mark)) {
        return text;
    }

    char *filled = place ? replace_mark(text, mark, place) : NULL;
    free(text);

    return filled;
}

static yyjson_mut_val *text_value(const Context *context, const char *pattern) {
    char *text = fill_in(duplicate(pattern), "folder", context->command->folder);
    text = fill_in(text, LONE_FILE, context->lone_file);
    ServerSource need;

    for (int i = 0; language_server_need(context->language, i, &need); i++) {
        char *program = downloaded_program(&need);
        text = fill_in(text, need.name, program);
        free(program);
    }

    yyjson_mut_val *value = text ? yyjson_mut_strcpy(context->message, text) : NULL;
    free(text);

    return value;
}

// Returns NULL for what JSON doesn't have.
static yyjson_mut_val *value_of(const Context *context, const toml_datum_t *option) {
    yyjson_mut_val *value = NULL;

    switch (option->type) {
    case TOML_STRING:
        return text_value(context, option->u.s);
    case TOML_BOOLEAN:
        return yyjson_mut_bool(context->message, option->u.boolean);
    case TOML_INT64:
        return yyjson_mut_sint(context->message, option->u.int64);
    case TOML_FP64:
        return yyjson_mut_real(context->message, option->u.fp64);
    case TOML_ARRAY:
        value = yyjson_mut_arr(context->message);

        for (int i = 0; i < option->u.arr.size; i++) {
            yyjson_mut_arr_append(value, value_of(context, &option->u.arr.elem[i]));
        }

        return value;
    case TOML_TABLE:
        value = yyjson_mut_obj(context->message);

        for (int i = 0; i < option->u.tab.size; i++) {
            yyjson_mut_obj_add_val(context->message, value, option->u.tab.key[i],
                                   value_of(context, &option->u.tab.value[i]));
        }

        return value;
    default:
        return NULL;
    }
}

static bool names_lone_file(const toml_datum_t *option) {
    bool names = option->type == TOML_STRING && strstr(option->u.s, "{" LONE_FILE "}");

    for (int i = 0; option->type == TOML_ARRAY && !names && i < option->u.arr.size; i++) {
        names = names_lone_file(&option->u.arr.elem[i]);
    }

    for (int i = 0; option->type == TOML_TABLE && !names && i < option->u.tab.size; i++) {
        names = names_lone_file(&option->u.tab.value[i]);
    }

    return names;
}

bool options_name_lone_file(const Language *language) {
    const toml_datum_t *options = language_server_options(language);

    return options && names_lone_file(options);
}

void add_options(yyjson_mut_doc *message, yyjson_mut_val *parameters, const Language *language,
                 const ServerCommand *command, const char *lone_file) {
    const toml_datum_t *options = language_server_options(language);

    if (options) {
        Context context = {message, language, command, lone_file};
        yyjson_mut_obj_add_val(message, parameters, "initializationOptions", value_of(&context, options));
    }
}
