#include "test.h"

#include "text/buffer.h"
#include "text/undo.h"

// The same operations on a flat array, simple enough to be obviously right.
typedef struct {
    char *bytes;
    size_t length;
} Model;

static void model_replace(Model *model, size_t start, size_t end, const char *text, size_t length) {
    size_t tail = model->length - end;
    char *bytes = malloc(start + length + tail + 1);
    memcpy(bytes, model->bytes, start);
    memcpy(bytes + start, text, length);
    memcpy(bytes + start + length, model->bytes + end, tail);
    free(model->bytes);
    *model = (Model){bytes, start + length + tail};
}

static Model model_copy(const Model *model) {
    Model copy = {malloc(model->length + 1), model->length};
    memcpy(copy.bytes, model->bytes, model->length);

    return copy;
}

typedef enum {
    CHECK_SAMPLED,
    CHECK_EVERY_OFFSET,
} Thoroughness;

// The text itself is always compared in full. Line lookups are slow to check at
// every offset of a large document, so sampling covers the steps in between.
static void check_same(const Buffer *buffer, const Model *model, Thoroughness thoroughness) {
    CHECK(buffer_length(buffer) == model->length);
    char *bytes = malloc(model->length + 1);
    CHECK(buffer_read(buffer, 0, model->length + 1, bytes) == model->length);
    CHECK(memcmp(bytes, model->bytes, model->length) == 0);
    free(bytes);

    size_t line = 0;
    CHECK(buffer_line_start(buffer, 0) == 0);

    bool every = thoroughness == CHECK_EVERY_OFFSET || model->length < 5000;

    for (size_t i = 0; i <= model->length; i++) {
        bool checked = every || i % 211 == 0 || i + 300 > model->length;
        CHECK(!checked || buffer_line_at(buffer, i) == line);

        if (i < model->length && model->bytes[i] == '\n') {
            line++;

            if (!checked) {
                continue;
            }

            CHECK(buffer_line_start(buffer, line) == i + 1);
            size_t end = i > 0 && model->bytes[i - 1] == '\r' ? i - 1 : i;
            CHECK(buffer_line_end(buffer, line - 1) == end);
        }
    }

    CHECK(buffer_line_count(buffer) == line + 1);
}

static void fuzz_buffer(uint64_t seed) {
    static const char alphabet[] = "ab \n\n\r\t\xC3\xA9\xF0\x9F\x98\x80";
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 1;
    size_t initial = seed % 5 == 0 ? 150000 : random_number(&random) % 300;
    Model model = {malloc(initial + 1), initial};

    for (size_t i = 0; i < initial; i++) {
        model.bytes[i] = alphabet[random_number(&random) % (sizeof alphabet - 1)];
    }

    char *bytes = malloc(initial + 1);
    memcpy(bytes, model.bytes, initial);
    Buffer *buffer = buffer_new(bytes, initial);

    enum { COPIES = 6 };
    Buffer *copies[COPIES] = {0};
    Model copied[COPIES] = {0};
    size_t typing = 0;

    for (int step = 0; step < 400; step++) {
        uint32_t action = random_number(&random) % 20;
        size_t slot = random_number(&random) % COPIES;

        if (action == 0) {
            buffer_free(copies[slot]);
            free(copied[slot].bytes);
            copies[slot] = buffer_copy(buffer);
            copied[slot] = model_copy(&model);
        } else if (action == 1 && copies[slot]) {
            buffer_restore(buffer, copies[slot]);
            free(model.bytes);
            model = model_copy(&copied[slot]);
        } else {
            size_t start = random_number(&random) % (model.length + 1);
            start = action > 9 && typing <= model.length ? typing : start;
            size_t end = start;

            if (action < 8) {
                size_t longest = model.length - start < 400 ? model.length - start : 400;
                end += random_number(&random) % (longest + 1);
            }

            static char text[70000];
            size_t length = action == 2 && seed % 5 == 0 ? sizeof text : random_number(&random) % 12;

            for (size_t i = 0; i < length; i++) {
                text[i] = alphabet[random_number(&random) % (sizeof alphabet - 1)];
            }

            buffer_replace(buffer, start, end, text, length);
            model_replace(&model, start, end, text, length);
            typing = start + length;
        }

        if (step % 40 == 0 || model.length < 2000) {
            check_same(buffer, &model, CHECK_SAMPLED);
        }
    }

    check_same(buffer, &model, CHECK_EVERY_OFFSET);
    buffer_free(buffer);
    free(model.bytes);

    // Copies must be untouched by later edits, and outlive the original.
    for (size_t i = 0; i < COPIES; i++) {
        if (copies[i]) {
            check_same(copies[i], &copied[i], CHECK_SAMPLED);
        }

        buffer_free(copies[i]);
        free(copied[i].bytes);
    }
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 40;

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        fuzz_buffer(seed);
    }

    printf("text: passed, seeds %llu to %llu\n", (unsigned long long)first, (unsigned long long)(first + rounds - 1));
}
