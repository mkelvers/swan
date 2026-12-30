#include "test.h"

#include "git/lines.h"

#include <stdbool.h>

typedef struct {
    size_t start;
    size_t length;
} Span;

static size_t split(const char *text, size_t length, Span *lines) {
    size_t count = 0;

    for (size_t i = 0; i < length;) {
        size_t end = i;

        while (end < length && text[end] != '\n') {
            end++;
        }

        end += end < length;
        lines[count++] = (Span){i, end - i};
        i = end;
    }

    return count;
}

static void check(const char *old, const char *text, const char *expected) {
    size_t count;
    LineChange *changes = lines_compare(old, strlen(old), text, strlen(text), &count);
    char found[256] = "";

    for (size_t i = 0; i < count; i++) {
        size_t used = strlen(found);
        snprintf(found + used, sizeof found - used, "%s%zu+%zu-%zu", i > 0 ? " " : "", changes[i].start,
                 changes[i].count, changes[i].old_count);
    }

    if (strcmp(found, expected) != 0) {
        fprintf(stderr, "found %s instead of %s\n", found, expected);
        CHECK(!"the same");
    }

    free(changes);
}

static void test_examples(void) {
    check("", "", "");
    check("a\nb\n", "a\nb\n", "");
    check("", "a\n", "0+1-0");
    check("a\nb\n", "", "0+0-2");
    check("a\nb\nc\n", "a\nx\nb\nc\n", "1+1-0");
    check("a\nb\nc\n", "a\nc\n", "1+0-1");
    check("a\nb\nc\n", "a\nx\nc\n", "1+1-1");
    check("a\nb\nc\n", "x\nb\ny\n", "0+1-1 2+1-1");

    // Breaks at the end, and other line ends.
    check("a\n", "a", "0+1-1");
    check("a\nb", "a\nb\n", "1+1-1");
    check("a", "a\nb", "0+2-1");
    check("a", "a", "");
    check("a\n", "a\n\n", "1+1-0");
    check("", "\n", "0+1-0");
    check("a\r\nb\r\n", "a\nb\n", "0+2-2");
    check("a\nb\r\nc\n", "a\nb\nc\n", "1+1-1");
    check("a\nb\nc\n", "a\nb\r\nc\n", "1+1-1");
    check("a\r", "a\r\n", "0+1-1");

    // Only the new function is new, although it ends in the same way.
    check("a {\n1\n}\n\nc {\n3\n}\n", "a {\n1\n}\n\nb {\n2\n}\n\nc {\n3\n}\n", "4+4-0");
    // A line that moved is old in one place and new in the other.
    check("a\nb\nc\nd\n", "b\nc\nd\na\n", "0+0-1 3+1-0");
    // None of these is there only once.
    check("x\ny\nx\ny\n", "y\nx\ny\ny\n", "0+0-1 2+1-0");
}

static void test_following(void) {
    static const char old[] = "a\nb\nc\nd\ne\n";
    static const char text[] = "new\na\nb\nC\ne\n";
    size_t count;
    LineChange *changes = lines_compare(old, strlen(old), text, strlen(text), &count);
    static const size_t expected[] = {1, 2, 3, 3, 4, 5};

    for (size_t i = 0; i < 6; i++) {
        CHECK(lines_follow(changes, count, i) == expected[i]);
    }

    free(changes);
}

static size_t random_text(uint64_t *random, char *text, int letters, size_t limit) {
    size_t lines = random_number(random) % (limit + 1);
    size_t length = 0;

    for (size_t i = 0; i < lines; i++) {
        text[length++] = (char)('a' + random_number(random) % (uint64_t)letters);

        if (random_number(random) % 8 == 0) {
            text[length++] = '\r';
        }

        text[length++] = '\n';
    }

    return length - (length > 0 && random_number(random) % 4 == 0);
}

static bool same_line(const char *a, Span x, const char *b, Span y) {
    return x.length == y.length && memcmp(a + x.start, b + y.start, x.length) == 0;
}

// What is between the changes has to be the same in both.
static void check_random(uint64_t seed) {
    enum { LIMIT = 40, LINES = 3000 };
    static char old[3 * LINES];
    static char text[3 * LINES];
    static Span old_lines[LINES + 1];
    static Span lines[LINES + 1];
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 7;
    size_t limit = seed % 50 == 0 ? LINES : LIMIT;
    int letters = 1 + (int)(random_number(&random) % 26);
    size_t old_length = random_text(&random, old, letters, limit);
    size_t length = random_text(&random, text, letters, limit);
    size_t old_count = split(old, old_length, old_lines);
    size_t line_count = split(text, length, lines);
    size_t count;
    LineChange *changes = lines_compare(old, old_length, text, length, &count);
    size_t old_place = 0;
    size_t place = 0;

    for (size_t i = 0; i <= count; i++) {
        LineChange change = i < count ? changes[i] : (LineChange){line_count, 0, old_count, 0};
        CHECK(i == count || change.count + change.old_count > 0);
        CHECK(i == 0 || i == count || change.start > place);
        CHECK(change.start >= place && change.start - place == change.old_start - old_place);

        for (; place < change.start; place++, old_place++) {
            CHECK(same_line(old, old_lines[old_place], text, lines[place]));
        }

        place += change.count;
        old_place += change.old_count;
    }

    CHECK(place == line_count && old_place == old_count);
    free(changes);
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 1000;
    test_examples();
    test_following();

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        check_random(seed);
    }

    printf("lines: passed\n");
}
