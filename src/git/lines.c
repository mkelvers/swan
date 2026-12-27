#include "lines.h"

#include "editor/text/allocate.h"

#include <stdbool.h>
#include <stdint.h>

// Looking for the fewest changes takes the square of this in time and memory. Beyond it, a part counts as all changed.
#define EDIT_LIMIT 512
#define DEPTH_LIMIT 64

typedef struct {
    const char *text;
    size_t length;
} Line;
typedef struct {
    uint32_t *lines; // Equal lines have the same number.
    bool *kept;      // Whether the line is in the other text too.
    size_t count;
} Side;
typedef struct {
    size_t old_start;
    size_t old_end;
    size_t start;
    size_t end;
} Part;
typedef struct {
    uint32_t old_count;
    uint32_t count;
    size_t place;
} Seen;
typedef struct {
    Side old;
    Side now;
    Seen *seen; // For each number, and empty between uses.
} Comparison;
typedef struct {
    size_t old_place;
    size_t place;
    size_t before; // The pair that comes before it in the longest row so far.
} Pair;

static size_t count_lines(const char *text, size_t length) {
    size_t count = length > 0 && text[length - 1] != '\n';

    for (size_t i = 0; i < length; i++) {
        count += text[i] == '\n';
    }

    return count;
}

static Line next_line(const char **text, const char *end) {
    const char *start = *text;
    const char *stop = memchr(start, '\n', (size_t)(end - start));
    stop = stop ? stop : end;
    *text = stop < end ? stop + 1 : end;
    size_t length = (size_t)(stop - start);

    return (Line){start, length - (length > 0 && start[length - 1] == '\r')};
}

static uint64_t hash_of(Line line) {
    uint64_t hash = 0xCBF29CE484222325u;

    for (size_t i = 0; i < line.length; i++) {
        hash = (hash ^ (unsigned char)line.text[i]) * 0x100000001B3u;
    }

    return hash ^ hash >> 32;
}

typedef struct {
    Line *lines; // The first one with each number.
    uint32_t *slots; // The number and 1, or 0.
    size_t mask;
    uint32_t count;
} Numbers;

static uint32_t number_of(Numbers *numbers, Line line) {
    size_t slot = hash_of(line) & numbers->mask;

    for (; numbers->slots[slot]; slot = (slot + 1) & numbers->mask) {
        Line other = numbers->lines[numbers->slots[slot] - 1];

        if (other.length == line.length && memcmp(other.text, line.text, line.length) == 0) {
            return numbers->slots[slot] - 1;
        }
    }

    numbers->lines[numbers->count] = line;
    numbers->slots[slot] = numbers->count + 1;

    return numbers->count++;
}

static Side read_side(Numbers *numbers, const char *text, size_t length, size_t count) {
    Side side = {allocate(count * sizeof *side.lines), allocate(count * sizeof *side.kept), count};
    const char *end = text + length;

    for (size_t i = 0; i < count; i++) {
        side.lines[i] = number_of(numbers, next_line(&text, end));
        side.kept[i] = false;
    }

    return side;
}

static void keep(Comparison *all, size_t old_place, size_t place) {
    all->old.kept[old_place] = true;
    all->now.kept[place] = true;
}

static bool same(const Comparison *all, size_t old_place, size_t place) {
    return all->old.lines[old_place] == all->now.lines[place];
}

// Myers' algorithm. It finds the fewest lines to take out and put in.
static void compare_closely(Comparison *all, Part part) {
    int64_t old_count = (int64_t)(part.old_end - part.old_start);
    int64_t count = (int64_t)(part.end - part.start);
    int64_t limit = old_count + count < EDIT_LIMIT ? old_count + count : EDIT_LIMIT;
    // How far each diagonal got, after every number of edits. Those after d edits begin at d * d.
    int32_t *reached = allocate((size_t)((limit + 1) * (limit + 1)) * sizeof *reached);
    int64_t edits = -1;
    int64_t diagonal = 0;

    for (int64_t d = 0; d <= limit && edits < 0; d++) {
        const int32_t *before = d > 0 ? reached + (d - 1) * (d - 1) + (d - 1) : NULL;
        int32_t *now = reached + d * d + d;

        for (int64_t k = -d; k <= d; k += 2) {
            bool down = k == -d || (k != d && before[k - 1] < before[k + 1]);
            int64_t x = d == 0 ? 0 : down ? before[k + 1] : before[k - 1] + 1;

            while (x < old_count && x - k < count && x - k >= 0 &&
                   same(all, part.old_start + (size_t)x, part.start + (size_t)(x - k))) {
                x++;
            }

            now[k] = (int32_t)x;

            if (x >= old_count && x - k >= count) {
                edits = d;
                diagonal = k;
                break;
            }
        }
    }

    int64_t x = old_count;

    for (int64_t d = edits; d >= 0; d--) {
        const int32_t *before = d > 0 ? reached + (d - 1) * (d - 1) + (d - 1) : NULL;
        bool down = d > 0 && (diagonal == -d || (diagonal != d && before[diagonal - 1] < before[diagonal + 1]));
        int64_t from = d == 0 ? 0 : down ? before[diagonal + 1] : before[diagonal - 1] + 1;

        for (; x > from; x--) {
            keep(all, part.old_start + (size_t)(x - 1), part.start + (size_t)(x - 1 - diagonal));
        }

        x = down ? from : from - 1;
        diagonal += down ? 1 : -1;
    }

    free(reached);
}

// The lines that both have exactly once, or rather the most of them that are in the same order in both.
static Pair *find_anchors(Comparison *all, Part part, size_t *count) {
    size_t old_count = part.old_end - part.old_start;
    Pair *pairs = allocate(old_count * sizeof *pairs);
    size_t *ends = allocate(old_count * sizeof *ends); // The best last pair of a row of each length.
    size_t found = 0;
    size_t longest = 0;

    for (size_t i = part.old_start; i < part.old_end; i++) {
        all->seen[all->old.lines[i]].old_count++;
    }

    for (size_t i = part.start; i < part.end; i++) {
        Seen *seen = &all->seen[all->now.lines[i]];
        seen->count++;
        seen->place = i;
    }

    for (size_t i = part.old_start; i < part.old_end; i++) {
        Seen seen = all->seen[all->old.lines[i]];

        if (seen.old_count != 1 || seen.count != 1) {
            continue;
        }

        size_t low = 0;
        size_t high = longest;

        while (low < high) {
            size_t middle = (low + high) / 2;

            if (pairs[ends[middle]].place < seen.place) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        pairs[found] = (Pair){i, seen.place, low > 0 ? ends[low - 1] : 0};
        ends[low] = found++;
        longest = low == longest ? longest + 1 : longest;
    }

    for (size_t i = part.old_start; i < part.old_end; i++) {
        all->seen[all->old.lines[i]] = (Seen){0};
    }

    for (size_t i = part.start; i < part.end; i++) {
        all->seen[all->now.lines[i]] = (Seen){0};
    }

    Pair *anchors = allocate(longest * sizeof *anchors);

    for (size_t i = longest, last = longest > 0 ? ends[longest - 1] : 0; i > 0; i--) {
        anchors[i - 1] = pairs[last];
        last = pairs[last].before;
    }

    free(pairs);
    free(ends);
    *count = longest;

    return anchors;
}

static void compare_part(Comparison *all, Part part, int depth) {
    while (part.old_start < part.old_end && part.start < part.end && same(all, part.old_start, part.start)) {
        keep(all, part.old_start++, part.start++);
    }

    while (part.old_start < part.old_end && part.start < part.end && same(all, part.old_end - 1, part.end - 1)) {
        keep(all, --part.old_end, --part.end);
    }

    if (part.old_start == part.old_end || part.start == part.end) {
        return;
    }

    size_t count = 0;
    Pair *anchors = depth < DEPTH_LIMIT ? find_anchors(all, part, &count) : NULL;

    if (count == 0) {
        free(anchors);
        compare_closely(all, part);
        return;
    }

    for (size_t i = 0; i < count; i++) {
        Pair anchor = anchors[i];
        keep(all, anchor.old_place, anchor.place);
        compare_part(all, (Part){part.old_start, anchor.old_place, part.start, anchor.place}, depth + 1);
        part.old_start = anchor.old_place + 1;
        part.start = anchor.place + 1;
    }

    free(anchors);
    compare_part(all, part, depth + 1);
}

static LineChange *collect(const Comparison *all, size_t *count) {
    LineChange *changes = NULL;
    size_t capacity = 0;
    size_t old_place = 0;
    size_t place = 0;
    *count = 0;

    while (old_place < all->old.count || place < all->now.count) {
        size_t old_start = old_place;
        size_t start = place;

        while (old_place < all->old.count && !all->old.kept[old_place]) {
            old_place++;
        }

        while (place < all->now.count && !all->now.kept[place]) {
            place++;
        }

        if (old_place == old_start && place == start) {
            old_place++;
            place++;
            continue;
        }

        if (*count == capacity) {
            capacity = capacity * 2 + 16;
            changes = reallocate(changes, capacity * sizeof *changes);
        }

        changes[(*count)++] = (LineChange){start, place - start, old_start, old_place - old_start};
    }

    return changes;
}

LineChange *lines_compare(const char *old, size_t old_length, const char *text, size_t length, size_t *count) {
    size_t old_count = count_lines(old, old_length);
    size_t new_count = count_lines(text, length);
    size_t slots = 16;

    while (slots < 2 * (old_count + new_count)) {
        slots *= 2;
    }

    Numbers numbers = {allocate((old_count + new_count) * sizeof(Line)), allocate(slots * sizeof(uint32_t)), slots - 1, 0};
    memset(numbers.slots, 0, slots * sizeof *numbers.slots);
    Comparison all = {.old = read_side(&numbers, old, old_length, old_count)};
    all.now = read_side(&numbers, text, length, new_count);
    all.seen = allocate(numbers.count * sizeof *all.seen);

    for (uint32_t i = 0; i < numbers.count; i++) {
        all.seen[i] = (Seen){0};
    }

    free(numbers.lines);
    free(numbers.slots);
    compare_part(&all, (Part){0, old_count, 0, new_count}, 0);
    LineChange *changes = collect(&all, count);
    free(all.old.lines);
    free(all.old.kept);
    free(all.now.lines);
    free(all.now.kept);
    free(all.seen);

    return changes;
}

size_t lines_follow(const LineChange *changes, size_t count, size_t line) {
    size_t followed = line;

    for (size_t i = 0; i < count && changes[i].old_start <= line; i++) {
        LineChange change = changes[i];
        size_t inside = line - change.old_start;

        if (inside < change.old_count) {
            return change.start + (inside < change.count ? inside : change.count > 0 ? change.count - 1 : 0);
        }

        followed = change.start + change.count + (inside - change.old_count);
    }

    return followed;
}
