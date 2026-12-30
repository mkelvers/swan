#include "keymap.h"

#include "editor/text/allocate.h"

#include <tomlc17.h>

#define KEYS_FILE "keys/mac.toml"

typedef struct {
    uint32_t key;
    unsigned modifiers;
    Command command;
} Binding;

typedef struct {
    Binding *bindings; // NULL until they are read.
    size_t count;
} Keymap;

static Keymap keymap;

static const struct {
    const char *name;
    unsigned modifier;
} modifier_names[] = {
    {"shift", MODIFIER_SHIFT},
    {"ctrl", MODIFIER_CONTROL},
    {"option", MODIFIER_OPTION},
    {"cmd", MODIFIER_COMMAND},
};
static const struct {
    const char *name;
    uint32_t key;
} key_names[] = {
    {"left", KEY_LEFT},
    {"right", KEY_RIGHT},
    {"up", KEY_UP},
    {"down", KEY_DOWN},
    {"home", KEY_HOME},
    {"end", KEY_END},
    {"pageup", KEY_PAGE_UP},
    {"pagedown", KEY_PAGE_DOWN},
    {"backspace", KEY_BACKSPACE},
    {"delete", KEY_DELETE},
    {"enter", KEY_ENTER},
    {"tab", KEY_TAB},
    {"escape", KEY_ESCAPE},
    {"space", ' '},
    {"f8", KEY_F8},
    {"f12", KEY_F12},
};

static unsigned find_modifier(const char *name, size_t length) {
    for (size_t i = 0; i < sizeof modifier_names / sizeof *modifier_names; i++) {
        if (strlen(modifier_names[i].name) == length && memcmp(modifier_names[i].name, name, length) == 0) {
            return modifier_names[i].modifier;
        }
    }

    return 0;
}

static uint32_t find_key(const char *name) {
    // Letters come in lowercase, also with Shift.
    if (name[0] > ' ' && name[0] <= '~' && !name[1] && !(name[0] >= 'A' && name[0] <= 'Z')) {
        return (uint32_t)name[0];
    }

    for (size_t i = 0; i < sizeof key_names / sizeof *key_names; i++) {
        if (strcmp(key_names[i].name, name) == 0) {
            return key_names[i].key;
        }
    }

    return 0;
}

static bool read_shortcut(const char *text, Binding *binding, char problem[ERROR_LIMIT]) {
    const char *plus;

    // A plus at the end is the key itself, as in "cmd++".
    while ((plus = strchr(text, '+')) && plus > text && plus[1]) {
        int length = (int)(plus - text);
        unsigned modifier = find_modifier(text, (size_t)length);

        if (!modifier || binding->modifiers & modifier) {
            snprintf(problem, ERROR_LIMIT, modifier ? "“%.*s” is there twice" : "there is no modifier called “%.*s”",
                     length < 50 ? length : 50, text);
            return false;
        }

        binding->modifiers |= modifier;
        text = plus + 1;
    }

    binding->key = find_key(text);

    if (!binding->key) {
        snprintf(problem, ERROR_LIMIT, "there is no key called “%.50s”", text);
    }

    return binding->key;
}

static Command find_command(const Keymap *keys, uint32_t key, unsigned modifiers) {
    for (size_t i = 0; i < keys->count; i++) {
        if (keys->bindings[i].key == key && keys->bindings[i].modifiers == modifiers) {
            return keys->bindings[i].command;
        }
    }

    return COMMAND_NONE;
}

static bool add_shortcut(Keymap *keys, Command command, toml_datum_t shortcut, char problem[ERROR_LIMIT]) {
    Binding binding = {.command = command};

    if (shortcut.type != TOML_STRING) {
        snprintf(problem, ERROR_LIMIT, "a command needs a shortcut or a list of them");
        return false;
    }

    if (!read_shortcut(shortcut.u.s, &binding, problem)) {
        return false;
    }

    Command other = find_command(keys, binding.key, binding.modifiers);

    if (other != COMMAND_NONE) {
        snprintf(problem, ERROR_LIMIT, "“%.50s” is already the shortcut of “%s”", shortcut.u.s, command_name(other));
        return false;
    }

    keys->bindings = reallocate(keys->bindings, (keys->count + 1) * sizeof *keys->bindings);
    keys->bindings[keys->count++] = binding;

    return true;
}

// "edit: new line" is new_line in the section edit.
static Command find_named(const char *section, const char *name) {
    char full[64];
    snprintf(full, sizeof full, "%s: %s", section, name);

    for (char *c = full; *c; c++) {
        *c = *c == '_' ? ' ' : *c;
    }

    return strchr(section, ' ') || strchr(name, ' ') ? COMMAND_NONE : command_named(full);
}

static bool add_command(Keymap *keys, const char *section, const char *name, toml_datum_t shortcuts, int *line,
                        char problem[ERROR_LIMIT]) {
    Command command = find_named(section, name);
    *line = shortcuts.lineno;

    if (command == COMMAND_NONE) {
        snprintf(problem, ERROR_LIMIT, "there is no command called “%.50s” in [%.50s]", name, section);
        return false;
    }

    if (shortcuts.type != TOML_ARRAY) {
        return add_shortcut(keys, command, shortcuts, problem);
    }

    for (int i = 0; i < shortcuts.u.arr.size; i++) {
        *line = shortcuts.u.arr.elem[i].lineno;

        if (!add_shortcut(keys, command, shortcuts.u.arr.elem[i], problem)) {
            return false;
        }
    }

    return true;
}

static bool add_section(Keymap *keys, const char *name, toml_datum_t section, int *line, char problem[ERROR_LIMIT]) {
    if (section.type != TOML_TABLE) {
        *line = section.lineno;
        snprintf(problem, ERROR_LIMIT, "“%.50s” has to be in a section", name);
        return false;
    }

    for (int i = 0; i < section.u.tab.size; i++) {
        if (!add_command(keys, name, section.u.tab.key[i], section.u.tab.value[i], line, problem)) {
            return false;
        }
    }

    return true;
}

static void add_line(const char *text, size_t length, int line, const char *reason, char problem[ERROR_LIMIT]) {
    const char *end = text + length;
    const char *newline;

    for (int i = 1; i < line && (newline = memchr(text, '\n', (size_t)(end - text))); i++) {
        text = newline + 1;
    }

    newline = memchr(text, '\n', (size_t)(end - text));
    int shown = (int)((newline ? newline : end) - text);
    snprintf(problem, ERROR_LIMIT, "line %d: %s: %.*s", line, reason, shown, text);
}

bool keymap_read(const char *text, size_t length, char problem[ERROR_LIMIT]) {
    toml_result_t result = toml_parse(text, length < INT32_MAX ? (int)length : INT32_MAX);

    if (!result.ok) {
        int line = 0;
        int start = 0;
        bool placed = sscanf(result.errmsg, "(line %d) %n", &line, &start) == 1 && start > 0;

        if (placed) {
            add_line(text, length, line, result.errmsg + start, problem);
        } else {
            snprintf(problem, ERROR_LIMIT, "%s", result.errmsg);
        }

        toml_free(result);
        return false;
    }

    Keymap read = {.bindings = allocate(0)};
    bool right = true;

    for (int i = 0; right && i < result.toptab.u.tab.size; i++) {
        int line;
        char reason[ERROR_LIMIT];
        right = add_section(&read, result.toptab.u.tab.key[i], result.toptab.u.tab.value[i], &line, reason);

        if (!right) {
            add_line(text, length, line, reason, problem);
        }
    }

    toml_free(result);

    if (!right) {
        free(read.bindings);
        return false;
    }

    free(keymap.bindings);
    keymap = read;

    return true;
}

static bool has_every_command(char problem[ERROR_LIMIT]) {
    for (int i = COMMAND_NONE + 1; i < COMMAND_COUNT; i++) {
        uint32_t key;
        unsigned modifiers;

        if (!keymap_shortcut((Command)i, &key, &modifiers)) {
            snprintf(problem, ERROR_LIMIT, "there is no shortcut for “%s”", command_name((Command)i));
            return false;
        }
    }

    return true;
}

static void load(void) {
    char *path = platform_resource(KEYS_FILE);
    char *text = NULL;
    size_t length;
    FileStamp stamp;
    char problem[ERROR_LIMIT];

    if (!platform_read(path, &text, &length, &stamp, problem) || !keymap_read(text, length, problem) ||
        !has_every_command(problem)) {
        platform_broken(path, problem);
    }

    free(text);
    free(path);
}

Command keymap_command(uint32_t key, unsigned modifiers, bool *extend) {
    if (!keymap.bindings) {
        load();
    }

    *extend = false;
    Command command = find_command(&keymap, key, modifiers);

    if (command != COMMAND_NONE || !(modifiers & MODIFIER_SHIFT)) {
        return command;
    }

    command = find_command(&keymap, key, modifiers & ~(unsigned)MODIFIER_SHIFT);
    *extend = command_moves(command);

    return *extend ? command : COMMAND_NONE;
}

bool keymap_shortcut(Command command, uint32_t *key, unsigned *modifiers) {
    if (!keymap.bindings) {
        load();
    }

    for (size_t i = 0; i < keymap.count; i++) {
        if (keymap.bindings[i].command == command) {
            *key = keymap.bindings[i].key;
            *modifiers = keymap.bindings[i].modifiers;
            return true;
        }
    }

    return false;
}
