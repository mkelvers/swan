#include "schema.h"

#include "editor/text/buffer.h"
#include "language/syntax/languages.h"
#include "platform/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCHEMA_FILE "settings.schema.json"

static void write_schema(const char *path, char *bytes, size_t length) {
    char *old;
    size_t old_length;
    FileStamp stamp;
    char error[ERROR_LIMIT];

    if (platform_stamp(path).file != 0 && platform_read(path, &old, &old_length, &stamp, error)) {
        bool same = old_length == length && memcmp(old, bytes, length) == 0;
        free(old);

        if (same) {
            free(bytes);
            return;
        }
    }

    Buffer *text = buffer_new(bytes, length);

    if (!platform_write(path, WRITE_DOCUMENT, "", 0, text, &stamp, error)) {
        fprintf(stderr, "swan: %s: %s\n", path, error);
    }

    buffer_free(text);
}

void update_schema(void) {
    char *config = platform_config_folder();

    if (!config) {
        return;
    }

    char *settings = path_join(config, "settings.toml");
    char *path = path_join(config, SCHEMA_FILE);
    char *resource = platform_resource(SCHEMA_FILE);
    char *bytes;
    size_t length;
    FileStamp stamp;
    char error[ERROR_LIMIT];

    if (platform_stamp(settings).file != 0 && resource) {
        if (platform_read(resource, &bytes, &length, &stamp, error)) {
            write_schema(path, bytes, length);
        } else {
            fprintf(stderr, "swan: %s: %s\n", resource, error);
        }
    }

    free(config);
    free(settings);
    free(path);
    free(resource);
}
