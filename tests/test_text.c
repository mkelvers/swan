#include "test.h"

#include "editor/text/buffer.h"
#include "editor/text/unicode.h"
#include "editor/text/walk.h"

#include <libproc.h>
#include <unistd.h>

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

static Place plain_walk(const Buffer *buffer, size_t line, size_t offset, size_t column, int tab_width) {
    Place place = {buffer_line_start(buffer, line), 0};
    size_t end = buffer_line_end(buffer, line);
    end = offset < end ? offset : end;

    while (place.offset < end) {
        char cluster[CLUSTER_LIMIT];
        size_t size = walk_cluster(buffer, place.offset, cluster);
        size_t columns = walk_columns(cluster, size, place.column, tab_width);

        if (place.offset + size > end || place.column + columns > column) {
            break;
        }

        place.offset += size;
        place.column += columns;
    }

    return place;
}

static void check_places(const Buffer *buffer, size_t offset, size_t extra_columns, int tab_width) {
    size_t line = buffer_line_at(buffer, offset);
    Place expected = plain_walk(buffer, line, offset, SIZE_MAX, tab_width);
    Place place = walk_to_offset(buffer, line, offset, tab_width);
    CHECK(place.offset == expected.offset && place.column == expected.column);

    size_t column = place.column + extra_columns;
    expected = plain_walk(buffer, line, SIZE_MAX, column, tab_width);
    place = walk_to_column(buffer, line, column, tab_width);
    CHECK(place.offset == expected.offset && place.column == expected.column);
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
        "ᄀ", "ᅡ", "ᆨ", "क", "\xE0\xA5\x8D", "\xD8\x80", "\r", "\xF0\x9F", "\x80", "\xFF",
    };
    size_t length = 0;

    for (size_t i = 0; i < pieces; i++) {
        const char *part = parts[random_number(random) % (sizeof parts / sizeof *parts)];
        memcpy(out + length, part, strlen(part));
        length += strlen(part);
    }

    return length;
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

    for (size_t i = 0; i < COPIES; i++) {
        buffer_free(copies[i]);
    }

    buffer_free(buffer);
}

static void test_places_stay_near(void) {
    enum { GAP = 100, LENGTH = 5000 * GAP };
    Places *places = places_new();
    size_t starts[] = {0, LENGTH + 1};

    for (size_t line = 0; line < 2; line++) {
        for (size_t offset = GAP; offset <= LENGTH; offset += GAP) {
            places_add(places, starts[line], 4, GAP, (Place){starts[line] + offset, offset});
        }
    }

    CHECK(places_find(places, starts[0], 4, LENGTH - 1, SIZE_MAX).offset >= LENGTH - 2 * GAP);
    CHECK(places_find(places, starts[1], 4, starts[1] + LENGTH - 1, SIZE_MAX).offset >= starts[1] + LENGTH - 2 * GAP);
    CHECK(places_find(places, starts[0], 4, LENGTH / 2, SIZE_MAX).offset >= LENGTH / 4);

    // Typing at the end of the first line moves the second one, but not in the copy.
    Places *copy = places_copy(places);
    places_edit(places, LENGTH, LENGTH, 7);
    CHECK(places_find(places, starts[0], 4, LENGTH, SIZE_MAX).offset >= LENGTH - 2 * GAP);
    CHECK(places_find(places, starts[1] + 7, 4, SIZE_MAX, SIZE_MAX).offset == starts[1] + 7 + LENGTH);
    CHECK(places_find(places, starts[1], 4, SIZE_MAX, SIZE_MAX).column == 0);
    CHECK(places_find(copy, starts[1], 4, SIZE_MAX, SIZE_MAX).offset == starts[1] + LENGTH);
    CHECK(places_find(copy, starts[0], 4, SIZE_MAX, SIZE_MAX).offset == LENGTH);
    places_free(places);
    places_free(copy);
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 40;
    test_official_clusters();
    test_decode();
    test_width_and_case();
    test_walk();
    test_place_before_split_accent();
    test_words_in_odd_places();
    test_work_in_long_words();
    test_places_stay_near();

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        fuzz_buffer(seed);
        fuzz_walk(seed);
        fuzz_words(seed);
        fuzz_places(seed);
    }

    printf("text: passed, seeds %llu to %llu\n", (unsigned long long)first, (unsigned long long)(first + rounds - 1));
}
