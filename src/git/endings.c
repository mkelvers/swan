#include "endings.h"

#include <string.h>

// This has to be exactly what convert.c of Git does. A "\r" on its own is enough for it to leave a file alone.
static bool looks_like_text(const char *text, size_t length, bool *has_pairs) {
    size_t printable = 0;
    size_t others = 0;
    *has_pairs = false;

    for (size_t i = 0; i < length; i++) {
        unsigned char byte = (unsigned char)text[i];

        if (byte == '\r') {
            if (i + 1 == length || text[i + 1] != '\n') {
                return false;
            }

            *has_pairs = true;
        } else if (byte == 0) {
            return false;
        } else if (byte != '\n') {
            bool control = byte == 0x7F || (byte < ' ' && !strchr("\b\t\f\x1B", byte));
            printable += !control;
            others += control;
        }
    }

    // Git leaves out this last byte too, because DOS ended files with it.
    others -= length > 0 && text[length - 1] == 0x1A;

    return printable / 128 >= others;
}

Endings settle_endings(Endings endings, const char *text, size_t length) {
    bool has_pairs;

    return endings == ENDINGS_GUESSED && looks_like_text(text, length, &has_pairs) && has_pairs ? ENDINGS_KEPT : endings;
}

bool converts_endings(Endings endings, const char *text, size_t length) {
    bool has_pairs;

    return endings == ENDINGS_CONVERTED || (endings == ENDINGS_GUESSED && looks_like_text(text, length, &has_pairs));
}

size_t unify_endings(char *text, size_t length) {
    size_t kept = 0;

    for (size_t i = 0; i < length; i++) {
        if (text[i] != '\r' || i + 1 == length || text[i + 1] != '\n') {
            text[kept++] = text[i];
        }
    }

    return kept;
}
