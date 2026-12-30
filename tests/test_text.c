#include "test.h"

#include "editor/text/buffer.h"
#include "editor/text/pieces.h"
#include "editor/text/unicode.h"
#include "editor/text/walk.h"

#include <libproc.h>
#include <unistd.h>
#include <malloc/malloc.h>

static Buffer *buffer_of(const char *text) {
    char *bytes = malloc(strlen(text) + 1);
    memcpy(bytes, text, strlen(text));

    return buffer_new(bytes, strlen(text));
}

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

static bool inside_character(const Model *model, size_t offset) {
    for (size_t i = offset < 3 ? 0 : offset - 3; i < offset; i++) {
        size_t size;
        unicode_decode(model->bytes + i, model->length - i, &size);

        if (i + size > offset) {
            return true;
        }
    }

    return false;
}

static void check_difference(const Buffer *before, const Model *old, const Buffer *after, const Model *new) {
    size_t shorter = old->length < new->length ? old->length : new->length;
    size_t start = 0;
    size_t tail = 0;

    while (start < shorter && old->bytes[start] == new->bytes[start]) {
        start++;
    }

    while (tail < shorter - start && old->bytes[old->length - 1 - tail] == new->bytes[new->length - 1 - tail]) {
        tail++;
    }

    bool same = start == old->length && start == new->length;

    while (inside_character(old, start) || inside_character(new, start)) {
        start--;
    }

    while (inside_character(old, old->length - tail) || inside_character(new, new->length - tail)) {
        tail--;
    }

    Change change;
    CHECK(buffer_difference(before, after, &change) == !same);
    CHECK(same || (change.start == start && change.old_end == old->length - tail && change.new_end == new->length - tail));
}

// Random text never has so many in a row.
static void test_only_newlines(void) {
    for (size_t length = 0; length < 1000; length++) {
        char *bytes = malloc(length + 1);
        memset(bytes, '\n', length);
        Buffer *buffer = buffer_new(bytes, length);
        CHECK(buffer_line_count(buffer) == length + 1);
        CHECK(buffer_line_at(buffer, length) == length);
        buffer_free(buffer);
    }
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
            CHECK(buffer_version(buffer) == buffer_version(copies[slot]));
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

            for (size_t i = 0; i < COPIES; i++) {
                CHECK(!copies[i] || buffer_version(copies[i]) < buffer_version(buffer));
            }
        }

        if (step % 40 == 0 || model.length < 2000) {
            check_same(buffer, &model, CHECK_SAMPLED);

            if (copies[slot]) {
                check_difference(copies[slot], &copied[slot], buffer, &model);
                check_difference(buffer, &model, copies[slot], &copied[slot]);
            }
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

static size_t encode(uint32_t point, char *out) {
    if (point < 0x80) {
        out[0] = (char)point;
        return 1;
    }

    size_t size = point < 0x800 ? 2 : point < 0x10000 ? 3 : 4;

    for (size_t i = size - 1; i > 0; i--) {
        out[i] = (char)(0x80 | (point & 0x3F));
        point >>= 6;
    }

    out[0] = (char)((0xF00u >> size) | point);

    return size;
}

static void test_official_clusters(void) {
    FILE *file = fopen("tests/data/GraphemeBreakTest.txt", "r");
    CHECK(file);
    char line[1024];
    int cases = 0;

    while (fgets(line, sizeof line, file)) {
        *strchr(line, '#') = 0;
        char text[256];
        size_t length = 0;
        size_t breaks[64];
        size_t count = 0;

        for (char *token = strtok(line, " \t\n"); token; token = strtok(NULL, " \t\n")) {
            if (strcmp(token, "÷") == 0) {
                breaks[count++] = length;
            } else if (strcmp(token, "×") != 0) {
                length += encode((uint32_t)strtoul(token, NULL, 16), text + length);
            }
        }

        if (count == 0) {
            continue;
        }

        size_t offset = 0;

        for (size_t i = 1; i < count; i++) {
            offset += unicode_cluster(text + offset, length - offset);
            CHECK(offset == breaks[i]);
        }

        cases++;
    }

    fclose(file);
    CHECK(cases > 700);
}

static void test_decode(void) {
    size_t size;
    CHECK(unicode_decode("é", 2, &size) == 0xE9 && size == 2);
    CHECK(unicode_decode("😀", 4, &size) == 0x1F600 && size == 4);

    static const char *const damaged[] = {"\x80", "\xC0\x80", "\xE2\x82", "\xED\xA0\x80", "\xF5\x80\x80\x80", "\xFF"};

    for (size_t i = 0; i < sizeof damaged / sizeof *damaged; i++) {
        CHECK(unicode_decode(damaged[i], strlen(damaged[i]), &size) == REPLACEMENT_CHARACTER && size == 1);
    }

    CHECK(!unicode_repair("", 0, &size) && !unicode_repair("é漢\0😀\uFFFD", 13, &size));
    char *repaired = unicode_repair("é\xFF漢\0\xE2\x82", 9, &size);
    CHECK(size == 15 && memcmp(repaired, "é\uFFFD漢\0\uFFFD\uFFFD", 15) == 0);
    free(repaired);
}

static void test_width_and_case(void) {
    CHECK(unicode_width("a", 1) == 1);
    CHECK(unicode_width("漢", 3) == 2);
    CHECK(unicode_width("😀", 4) == 2);
    CHECK(unicode_width("❤", 3) == 1);
    CHECK(unicode_width("❤️", 6) == 2);
    CHECK(unicode_width("🇩🇰", 8) == 2);
    CHECK(unicode_fold('Q') == 'q');
    CHECK(unicode_fold(0xC5) == 0xE5);
}

static void test_walk(void) {
    Buffer *buffer = buffer_of("one, two\n\t漢x 👩‍👩‍👧é\r\nend");
    size_t second = buffer_line_start(buffer, 1);

    size_t offset = 0;
    size_t stops[64];
    size_t count = 0;

    while (offset < buffer_length(buffer)) {
        stops[count++] = offset;
        offset = walk_next(buffer, offset);
    }

    for (; count > 0; count--) {
        offset = walk_previous(buffer, offset);
        CHECK(offset == stops[count - 1]);
    }

    CHECK(walk_word_right(buffer, 0) == 3);
    CHECK(walk_word_right(buffer, 3) == 4);
    CHECK(walk_word_right(buffer, 4) == 8);
    CHECK(walk_word_left(buffer, 8) == 5);

    size_t start, end;
    walk_word(buffer, 6, &start, &end);
    CHECK(start == 5 && end == 8);
    walk_word(buffer, 8, &start, &end);
    CHECK(start == 5 && end == 8);

    CHECK(walk_to_offset(buffer, 1, second + 1, 4).column == 4);
    CHECK(walk_to_offset(buffer, 1, second + 4, 4).column == 6);
    CHECK(walk_to_column(buffer, 1, 5, 4).offset == second + 1);
    CHECK(walk_to_column(buffer, 1, 6, 4).offset == second + 4);
    CHECK(walk_to_column(buffer, 1, 999, 4).offset == buffer_line_end(buffer, 1));
    buffer_free(buffer);
}

static void fuzz_walk(uint64_t seed) {
    uint64_t random = seed + 77;
    char *bytes = malloc(400);

    for (size_t i = 0; i < 400; i++) {
        static const char mix[] = "ab \n\r\xCC\x81\xF0\x9F\x87\xA9\xF0\x9F\x87\xB0\xE2\x80\x8D\xFF";
        bytes[i] = mix[random_number(&random) % (sizeof mix - 1)];
    }

    Buffer *buffer = buffer_new(bytes, 400);

    for (size_t offset = 0; offset <= 400; offset++) {
        CHECK(offset == 400 ? walk_next(buffer, offset) == 400 : walk_next(buffer, offset) > offset);
        CHECK(offset == 0 || walk_previous(buffer, offset) < offset);
        size_t start, end;
        walk_word(buffer, offset, &start, &end);
        CHECK(start <= offset && offset <= end);
        CHECK(walk_word_left(buffer, offset) <= offset && walk_word_right(buffer, offset) >= offset);
        size_t line = buffer_line_at(buffer, offset);
        Place place = walk_to_offset(buffer, line, offset, 4);
        CHECK(place.offset <= offset);
        CHECK(walk_to_column(buffer, line, place.column, 4).offset == place.offset);
    }

    buffer_free(buffer);
}

typedef struct {
    size_t stops[3001];
    int kinds[3001];
    size_t count;
} Clusters;

static Clusters clusters_of(const Buffer *buffer) {
    Clusters clusters = {0};

    for (size_t offset = 0; offset < buffer_length(buffer); offset = walk_next(buffer, offset)) {
        char byte;
        buffer_read(buffer, offset, 1, &byte);
        bool line_end = byte == '\n' || byte == '\r';
        bool space = byte == ' ' || byte == '\t';
        bool mark = byte && strchr("`~!@#$%^&*()-=+[{]}\\|;:'\",.<>/?", byte);
        clusters.kinds[clusters.count] = line_end ? 0 : space ? 1 : mark ? 2 : 3;
        clusters.stops[clusters.count++] = offset;
    }

    clusters.stops[clusters.count] = buffer_length(buffer);

    return clusters;
}

// Words are found a block at a time, and have to be the same as when looking at one character after another.
static void fuzz_words(uint64_t seed) {
    static const char *const parts[] = {"a", "Z", "_", "0", "\x01", "\x7F", " ", "\t", ".", "(", "\n", "\r\n",
                                        "\u4E2D", "\u0301", "\u0600", "\U0001F1E9\U0001F1F0", "\U0001F1E9",
                                        "\U0001F600", "\u200D", "\uFE0F", "\u3002", "!\u0308", "#\uFE0F\u20E3",
                                        "\u1100", "\u1161\u11A8", "\uAC00", "\uAC01\u11A8", "\u11A8", "\u0903",
                                        "\u0915", "\u094D", "\u0915\u094D\u200D\u0915", "\xD8", "\x80"};
    uint64_t random = seed + 99;
    char *bytes = malloc(3000);
    size_t length = 0;

    while (length < 2900) {
        const char *part = parts[random_number(&random) % (sizeof parts / sizeof *parts)];

        for (uint64_t times = random_number(&random) % 8 ? 1 : random_number(&random) % 200;
             times > 0 && length < 2900; times--) {
            memcpy(bytes + length, part, strlen(part));
            length += strlen(part);
        }
    }

    Buffer *buffer = buffer_new(bytes, length);
    Clusters clusters = clusters_of(buffer);

    for (size_t i = 0; i <= clusters.count; i++) {
        size_t offset = clusters.stops[i];
        size_t before = i;
        size_t first = i;
        size_t last = i;
        size_t line_start = buffer_line_start(buffer, buffer_line_at(buffer, offset));

        char first_byte = 0;
        buffer_read(buffer, line_start, 1, &first_byte);

        // It is only exact near the start of the line, and if that isn't damaged.
        if (offset > line_start && offset - line_start <= CLUSTER_LIMIT * 4 && first_byte != '\x80') {
            CHECK(walk_previous(buffer, offset) == clusters.stops[i - 1]);
        }

        while (before > 0 && clusters.kinds[before - 1] == 3) {
            before--;
        }

        CHECK(walk_word_start(buffer, offset) == clusters.stops[before]);

        while (first > 0 && clusters.kinds[first - 1] == 1) {
            first--;
        }

        if (first > 0) {
            int kind = clusters.kinds[--first];

            while (kind != 0 && first > 0 && clusters.kinds[first - 1] == kind) {
                first--;
            }
        }

        CHECK(walk_word_left(buffer, offset) == clusters.stops[first]);

        while (last < clusters.count && clusters.kinds[last] == 1) {
            last++;
        }

        if (last < clusters.count) {
            int kind = clusters.kinds[last++];

            while (kind != 0 && last < clusters.count && clusters.kinds[last] == kind) {
                last++;
            }
        }

        CHECK(walk_word_right(buffer, offset) == clusters.stops[last]);
    }

    buffer_free(buffer);
}

static void test_words_in_odd_places(void) {
    // The cursor can be inside a character once what was between its bytes is deleted.
    Buffer *buffer = buffer_of("\xD8\x80 \u3002");
    CHECK(walk_word_right(buffer, 1) == 2);
    CHECK(walk_word_right(buffer, 0) == 6);
    buffer_free(buffer);

    // Longer than a cluster can be, so it is cut.
    enum { SIGNS = 257 };
    char text[SIGNS * 2 + 2] = {0};

    for (size_t i = 0; i < SIGNS; i++) {
        memcpy(text + i * 2, "\u0600", 2);
    }

    text[SIGNS * 2] = '.';
    buffer = buffer_of(text);
    CHECK(walk_word_right(buffer, 0) == SIGNS * 2 + 1);
    buffer_free(buffer);
}

// Unlike time, this doesn't depend on what else the computer does.
static uint64_t instructions(void) {
    struct rusage_info_v4 usage;
    CHECK(proc_pid_rusage(getpid(), RUSAGE_INFO_V4, (rusage_info_t *)&usage) == 0);

    return usage.ri_instructions;
}

static void test_work_in_long_words(void) {
    static const char *const parts[] = {"!\u0308", "#\uFE0F\u20E3", "\u4E2D", ".", "a",
                                        "\u2764\uFE0F", "\U0001F1E9\U0001F1F0", "\u1100\u1161\u11A8", "\x01"};

    for (size_t i = 0; i < sizeof parts / sizeof *parts; i++) {
        size_t size = strlen(parts[i]);
        size_t length = 100000 / size * size;
        char *bytes = malloc(length);

        for (size_t j = 0; j < length; j += size) {
            memcpy(bytes + j, parts[i], size);
        }

        Buffer *buffer = buffer_new(bytes, length);
        size_t offset = 0;
        uint64_t begin = instructions();

        while (offset < length) {
            offset = walk_next(buffer, offset);
        }

        uint64_t once = instructions() - begin;
        begin = instructions();
        CHECK(walk_word_right(buffer, 0) == length);
        CHECK(instructions() - begin < once * 10);
        begin = instructions();
        CHECK(walk_word_left(buffer, length) == 0);
        CHECK(instructions() - begin < once * 40);
        buffer_free(buffer);
    }
}

static Place plain_walk(const Buffer *buffer, const Model *model, size_t line, size_t offset, size_t column, int tab_width) {
    Place place = {buffer_line_start(buffer, line), 0};
    size_t end = buffer_line_end(buffer, line);
    end = offset < end ? offset : end;

    while (place.offset < end) {
        const char *cluster = model->bytes + place.offset;
        size_t rest = model->length - place.offset;
        size_t size = unicode_cluster(cluster, rest < CLUSTER_LIMIT ? rest : CLUSTER_LIMIT);
        size_t columns = walk_columns(cluster, size, place.column, tab_width);

        if (place.offset + size > end || place.column + columns > column) {
            break;
        }

        place.offset += size;
        place.column += columns;
    }

    return place;
}

static Model model_of(const Buffer *buffer) {
    Model model = {malloc(buffer_length(buffer) + 1), buffer_length(buffer)};
    CHECK(buffer_read(buffer, 0, model.length, model.bytes) == model.length);

    return model;
}

static void check_places(const Buffer *buffer, size_t offset, size_t extra_columns, int tab_width) {
    Model model = model_of(buffer);
    size_t line = buffer_line_at(buffer, offset);
    Place expected = plain_walk(buffer, &model, line, offset, SIZE_MAX, tab_width);
    Place place = walk_to_offset(buffer, line, offset, tab_width);
    CHECK(place.offset == expected.offset && place.column == expected.column);

    size_t column = place.column + extra_columns;
    expected = plain_walk(buffer, &model, line, SIZE_MAX, column, tab_width);
    place = walk_to_column(buffer, line, column, tab_width);
    CHECK(place.offset == expected.offset && place.column == expected.column);
    free(model.bytes);
}

static void check_clusters(const Buffer *buffer) {
    Model model = model_of(buffer);

    for (size_t offset = 0; offset < model.length;) {
        char cluster[CLUSTER_LIMIT];
        size_t rest = model.length - offset;
        size_t size = walk_cluster(buffer, offset, cluster);
        CHECK(size == unicode_cluster(model.bytes + offset, rest < CLUSTER_LIMIT ? rest : CLUSTER_LIMIT));
        CHECK(memcmp(cluster, model.bytes + offset, size) == 0);
        offset += size;
    }

    free(model.bytes);
}

static void test_place_before_split_accent(void) {
    enum { LENGTH = 16 * 1024 };
    char *bytes = malloc(LENGTH + 1);
    memset(bytes, 'x', LENGTH);
    bytes[LENGTH] = '\xCC';
    Buffer *buffer = buffer_new(bytes, LENGTH + 1);
    CHECK(walk_to_offset(buffer, 0, LENGTH + 1, 4).column == LENGTH + 1);
    buffer_replace(buffer, LENGTH + 1, LENGTH + 1, "\x81", 1);
    CHECK(walk_to_offset(buffer, 0, LENGTH + 2, 4).column == LENGTH);
    CHECK(walk_to_offset(buffer, 0, LENGTH, 4).offset == LENGTH - 1);
    buffer_free(buffer);
}

static size_t random_text(uint64_t *random, size_t pieces, char *out) {
    // Wide characters, tabs, and parts that join with whatever is next to them:
    // accents, flags, families, Hangul, Devanagari, a prepended mark, damaged bytes.
    static const char *const parts[] = {
        "a", "plain text ", "\t", "漢", "😀", "\xCC\x81", "🇩", "🇰", "👩", "\xE2\x80\x8D", "\xEF\xB8\x8F",
        "ᄀ", "ᅡ", "ᆨ", "한", "하", "é", "क", "ि", "\xE0\xA5\x8D", "🏽", "\xD8\x80", "\r", "\xF0\x9F", "\x80", "\xFF",
    };
    size_t length = 0;

    for (size_t i = 0; i < pieces; i++) {
        const char *part = parts[random_number(random) % (sizeof parts / sizeof *parts)];
        memcpy(out + length, part, strlen(part));
        length += strlen(part);
    }

    return length;
}

// Many characters are walked through at once, but the last one before others can still join with them.
static void test_long_runs(void) {
    static const char *const parts[] = {"a", "é", "ж", "漢", "한", "하", "क", "😀", "\t", "🇩", "\xFF"};
    static const char *const ends[] = {"", "\xCC\x81", "ᆨ", "\xE2\x80\x8D😀", "\xEF\xB8\x8F", "\xD8\x80", "a", "\t", "\xE6\xBC",
                                       "\xCD\xAF", "\xD2\x83"};

    for (size_t i = 0; i < sizeof parts / sizeof *parts * (sizeof ends / sizeof *ends); i++) {
        const char *part = parts[i / (sizeof ends / sizeof *ends)];
        const char *end = ends[i % (sizeof ends / sizeof *ends)];
        char *bytes = malloc(300);
        size_t length = 0;

        while (length < 150) {
            memcpy(bytes + length, part, strlen(part));
            length += strlen(part);
        }

        memcpy(bytes + length, end, strlen(end));
        length += strlen(end);
        memset(bytes + length, 'b', 70);
        length += 70;
        Buffer *buffer = buffer_new(bytes, length);

        for (size_t offset = 0; offset <= length; offset++) {
            check_places(buffer, offset, offset % 3, 4);
        }

        buffer_free(buffer);
    }
}

static void fuzz_places(uint64_t seed) {
    enum { LONGEST_PART = 16, COPIES = 4 };
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 5;
    // Only the large size spans several pieces in the build with full-size ones.
    size_t initial = seed % 5 == 0 ? 12000 : 1500;
    char *bytes = malloc(initial * LONGEST_PART);
    size_t filled = random_text(&random, initial, bytes);
    // Half the runs have several long lines, where an edit moves the ones below.
    uint32_t newline_odds = seed % 2 ? 6 : 40;

    for (size_t i = 0; seed % 2 && i < 6; i++) {
        bytes[random_number(&random) % filled] = '\n';
    }

    Buffer *buffer = buffer_new(bytes, filled);
    Buffer *copies[COPIES] = {0};
    size_t typing = buffer_length(buffer);

    for (int step = 0; step < 150; step++) {
        uint32_t action = random_number(&random) % 16;
        size_t slot = random_number(&random) % COPIES;
        size_t length = buffer_length(buffer);
        typing = typing < length ? typing : length;

        if (action == 0) {
            buffer_free(copies[slot]);
            copies[slot] = buffer_copy(buffer);
        } else if (action == 1 && copies[slot]) {
            buffer_restore(buffer, copies[slot]);
        } else {
            // Mostly typing and deleting in one spot, sometimes just after a walk
            // has ended there, and sometimes somewhere new.
            char text[8 * LONGEST_PART];
            size_t start = action < 5 ? random_number(&random) % (length + 1) : typing;
            size_t removed = action % 3 == 0 ? random_number(&random) % 9 : 0;
            removed = removed < length - start ? removed : length - start;
            size_t added = random_text(&random, random_number(&random) % 8, text);

            if (random_number(&random) % newline_odds == 0) {
                text[0] = '\n';
                added = added ? added : 1;
            }

            buffer_replace(buffer, start, start + removed, text, added);
            typing = start + added;
        }

        length = buffer_length(buffer);
        const Buffer *checked = action == 2 && copies[slot] ? copies[slot] : buffer;
        size_t near = typing + random_number(&random) % 24;
        size_t limit = buffer_length(checked);
        check_places(checked, near < limit ? near : limit, 0, 4);
        check_places(checked, random_number(&random) % (limit + 1), 1, action == 3 ? 8 : 4);
    }

    check_clusters(buffer);

    for (size_t i = 0; i < COPIES; i++) {
        buffer_free(copies[i]);
    }

    buffer_free(buffer);
}

static void test_line_count(void) {
    enum { LONGEST = 600 };

    for (size_t gap = 1; gap < 4; gap++) {
        for (size_t length = 0; length < LONGEST; length++) {
            char *bytes = malloc(length + 1);
            size_t newlines = 0;

            for (size_t i = 0; i < length; i++) {
                bytes[i] = i % gap == 0 ? '\n' : 'a';
                newlines += bytes[i] == '\n';
            }

            Buffer *buffer = buffer_new(bytes, length);
            CHECK(buffer_line_count(buffer) == newlines + 1);
            buffer_free(buffer);
        }
    }
}

// The cursor and the view can be far apart on one line, and neither may have to walk far on the next frame.
static void test_places_everywhere(void) {
    enum { LENGTH = 400000, FAR = 4096 };
    char *bytes = malloc(LENGTH);

    for (size_t i = 0; i < LENGTH; i += 2) {
        memcpy(bytes + i, "é", 2);
    }

    Buffer *buffer = buffer_new(bytes, LENGTH);

    for (int frame = 0; frame < 3; frame++) {
        walk_to_offset(buffer, 0, LENGTH, 4);
        walk_to_column(buffer, 0, LENGTH / 8, 4);
    }

    for (size_t offset = 0; offset <= LENGTH; offset += 100) {
        CHECK(offset - buffer_recall(buffer, 0, 4, offset, SIZE_MAX).offset < FAR);
    }

    // An edit only forgets what is after it.
    Buffer *copy = buffer_copy(buffer);
    buffer_replace(buffer, LENGTH / 2, LENGTH / 2, "x", 1);
    CHECK(LENGTH / 2 - buffer_recall(buffer, 0, 4, LENGTH, SIZE_MAX).offset < FAR);
    buffer_free(copy);
    buffer_free(buffer);
}

// Undo may only leave a short walk to any place, and hardly one to where the view was.
static void test_places_after_undo(void) {
    enum { LENGTH = 1000000, VIEW = 700000, NEAR = PIECE_LIMIT / 8, FAR = LENGTH / 32, MOST = 100 };
    static const Change edits[] = {{0, LENGTH, 0}, {0, 0, 0}, {LENGTH / 2, LENGTH, 0}, {VIEW, VIEW + 2, 0}};

    for (size_t i = 0; i < sizeof edits / sizeof *edits; i++) {
        char *bytes = malloc(LENGTH);

        for (size_t offset = 0; offset < LENGTH; offset += 2) {
            memcpy(bytes + offset, "é", 2);
        }

        Buffer *buffer = buffer_new(bytes, LENGTH);
        walk_to_offset(buffer, 0, LENGTH, 4);
        walk_to_offset(buffer, 0, VIEW, 4);
        Buffer *before = buffer_copy(buffer);
        buffer_replace(buffer, edits[i].start, edits[i].old_end, "x", 1);
        walk_to_offset(buffer, 0, edits[i].start, 4);
        Buffer *after = buffer_copy(buffer);

        for (int round = 0; round < 2; round++) {
            buffer_restore(buffer, before);

            for (size_t offset = 0; offset <= LENGTH; offset += 100) {
                CHECK(offset - buffer_recall(buffer, 0, 4, offset, SIZE_MAX).offset < FAR);
            }

            for (size_t offset = VIEW - NEAR; offset <= VIEW + NEAR; offset += NEAR / 4) {
                CHECK(offset - buffer_recall(buffer, 0, 4, offset, SIZE_MAX).offset <= NEAR);
            }

            buffer_restore(buffer, after);
        }

        // The history has a copy for every step, so each has to be small.
        size_t kept = 0;

        for (size_t offset = LENGTH; offset > 0; kept++) {
            size_t found = buffer_recall(before, 0, 4, offset, SIZE_MAX).offset;
            offset = found > 0 ? found - 1 : 0;
        }

        CHECK(kept < MOST);
        buffer_free(before);
        buffer_free(after);
        buffer_free(buffer);
    }
}

static Buffer *accented_lines(size_t lines, size_t length) {
    size_t total = lines * (length + 1);
    char *bytes = malloc(total);

    for (size_t start = 0; start < total; start += length + 1) {
        for (size_t i = 0; i < length; i += 2) {
            memcpy(bytes + start + i, "é", 2);
        }

        bytes[start + length] = '\n';
    }

    return buffer_new(bytes, total);
}

// What undo brings back is on the screen, or where the cursor goes at the end of the line.
static void test_places_near_view(void) {
    enum { LENGTH = 1000000, NEAR = 2048 };
    Buffer *buffer = accented_lines(1, LENGTH);
    walk_to_offset(buffer, 0, SIZE_MAX, 4);

    for (size_t view = 76500; view < LENGTH; view += 250000) {
        walk_to_offset(buffer, 0, view, 4);
        Buffer *copy = buffer_copy(buffer);
        CHECK(view - buffer_recall(copy, 0, 4, view, SIZE_MAX).offset < NEAR);
        CHECK(LENGTH - buffer_recall(copy, 0, 4, LENGTH, SIZE_MAX).offset < NEAR);
        buffer_free(copy);
    }

    buffer_free(buffer);
}

// Undo and redo hand places back and forth, and may not lose any on the way.
static void test_places_after_many_undos(void) {
    enum { LINES = 12, LENGTH = 200000, FAR = LENGTH / 32 };
    Buffer *buffer = accented_lines(LINES, LENGTH);
    size_t total = buffer_length(buffer);

    for (size_t line = 0; line < LINES; line++) {
        walk_to_offset(buffer, line, SIZE_MAX, 4);
    }

    Buffer *before = buffer_copy(buffer);
    buffer_replace(buffer, 0, total, "x", 1);

    for (int round = 0; round < 6; round++) {
        Buffer *after = buffer_copy(buffer);
        buffer_restore(buffer, before);
        buffer_free(before);

        for (size_t offset = 0; offset < total; offset += 500) {
            size_t start = buffer_line_start(buffer, buffer_line_at(buffer, offset));
            CHECK(offset - buffer_recall(buffer, start, 4, offset, SIZE_MAX).offset < FAR);
        }

        // Looking around adds places, and these may not push out the others.
        walk_to_offset(buffer, (size_t)round, (size_t)round * (LENGTH + 1) + LENGTH / 3, 4);
        before = buffer_copy(buffer);
        buffer_restore(buffer, after);
        buffer_free(after);
    }

    buffer_free(before);
    buffer_free(buffer);
}

static void test_places_after_edit_and_undo(void) {
    enum { LENGTH = 200000 };
    Buffer *buffer = accented_lines(1, LENGTH);
    walk_to_offset(buffer, 0, LENGTH, 4);
    buffer_free(buffer_copy(buffer));
    buffer_replace(buffer, LENGTH / 2, LENGTH / 2, "xx", 2);
    walk_to_offset(buffer, 0, LENGTH + 2, 4);

    Buffer *copy = buffer_copy(buffer);
    buffer_replace(buffer, 0, buffer_length(buffer), "", 0);
    buffer_restore(buffer, copy);
    CHECK(walk_to_offset(buffer, 0, LENGTH + 2, 4).column == LENGTH / 2 + 2);
    buffer_free(copy);
    buffer_free(buffer);
}

// Two tabs of the same file are one file for its server, so it can get the text of the other one.
static void test_restore_of_another_text(void) {
    enum { LENGTH = 200000 };
    Buffer *buffer = accented_lines(1, LENGTH);
    walk_to_offset(buffer, 0, LENGTH, 4);
    Buffer *other = accented_lines(1, LENGTH);
    buffer_replace(other, LENGTH / 2, LENGTH / 2, "xx", 2);
    walk_to_offset(other, 0, LENGTH, 4);
    size_t length = buffer_length(other);
    buffer_restore(buffer, other);
    buffer_free(other);
    CHECK(buffer_length(buffer) == length);
    CHECK(LENGTH - buffer_recall(buffer, 0, 4, LENGTH, SIZE_MAX).offset < LENGTH / 4);
    CHECK(walk_to_offset(buffer, 0, LENGTH + 2, 4).column == LENGTH / 2 + 2);
    buffer_replace(buffer, 0, 0, "y", 1);
    CHECK(buffer_length(buffer) == length + 1);
    buffer_free(buffer);
}

static size_t memory_in_use(void) {
    malloc_statistics_t statistics;
    malloc_zone_statistics(NULL, &statistics);

    return statistics.size_in_use;
}

// Two tabs with the same path hand their texts to the same copy.
static void test_memory_of_restores(void) {
    enum { PIECES = 500, ROUNDS = 100, MOST = 20000 };
    Buffer *buffer = buffer_new(NULL, 0);
    size_t used = 0;

    for (int round = 0; round < ROUNDS; round++) {
        Buffer *other = buffer_new(NULL, 0);

        for (int i = 0; i < PIECES; i++) {
            buffer_replace(other, 0, 0, "text", 4);
        }

        buffer_restore(buffer, other);
        buffer_free(other);
        used = round == 0 ? memory_in_use() : used;
    }

    // The checker for memory holds on to what was freed.
    CHECK(__has_feature(address_sanitizer) || memory_in_use() < used + MOST);
    buffer_free(buffer);
}

// The history has a copy for every step.
static void test_memory_of_copies(void) {
    enum { LINES = 20, LENGTH = 100000, STEPS = 100, MOST = 8192 };
    Buffer *buffer = accented_lines(LINES, LENGTH);
    Buffer *copies[STEPS];

    for (size_t line = 0; line < LINES; line++) {
        walk_to_offset(buffer, line, SIZE_MAX, 4);
    }

    size_t used = memory_in_use();

    for (size_t step = 0; step < STEPS; step++) {
        copies[step] = buffer_copy(buffer);
        buffer_replace(buffer, LENGTH / 2 + step, LENGTH / 2 + step, "x", 1);

        // The view moves sideways on all lines.
        for (size_t line = 0; line < LINES; line++) {
            walk_to_offset(buffer, line, buffer_line_start(buffer, line) + step * 5 % 18 * 5000 + 1000, 4);
        }
    }

    CHECK(memory_in_use() - used < STEPS * MOST);

    for (size_t step = 0; step < STEPS; step++) {
        buffer_free(copies[step]);
    }

    buffer_free(buffer);
}

static void test_places_of_lines(void) {
    enum { GAP = 100, LENGTH = 50 * GAP };
    Places *places = places_new();
    size_t starts[] = {0, LENGTH + 1};

    for (size_t line = 0; line < 2; line++) {
        for (size_t offset = GAP; offset <= LENGTH; offset += GAP) {
            places_add(places, starts[line], 4, GAP, (Place){starts[line] + offset, offset});
        }
    }

    // Typing at the end of the first line moves the second one.
    places_edit(places, LENGTH, LENGTH, 7);
    CHECK(places_find(places, starts[0], 4, LENGTH, SIZE_MAX).offset == LENGTH - GAP);
    CHECK(places_find(places, starts[1] + 7, 4, SIZE_MAX, SIZE_MAX).offset == starts[1] + 7 + LENGTH);
    CHECK(places_find(places, starts[1], 4, SIZE_MAX, SIZE_MAX).column == 0);
    places_free(places);
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 40;
    test_only_newlines();
    test_official_clusters();
    test_decode();
    test_width_and_case();
    test_walk();
    test_place_before_split_accent();
    test_long_runs();
    test_words_in_odd_places();
    test_work_in_long_words();
    test_places_of_lines();
    test_line_count();

    // These are slow and do the same for every seed.
    if (first == 0) {
        test_places_everywhere();
        test_places_after_undo();
        test_places_after_many_undos();
        test_places_near_view();
        test_places_after_edit_and_undo();
        test_restore_of_another_text();
        test_memory_of_restores();
        test_memory_of_copies();
    }

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        fuzz_buffer(seed);
        fuzz_walk(seed);
        fuzz_words(seed);
        fuzz_places(seed);
    }

    printf("text: passed, seeds %llu to %llu\n", (unsigned long long)first, (unsigned long long)(first + rounds - 1));
}
