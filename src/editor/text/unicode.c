#include "unicode.h"

#include "allocate.h"
#include "unicode_tables.h"

#include <stdbool.h>

#define COUNT(array) (sizeof(array) / sizeof *(array))

uint32_t unicode_decode(const char *text, size_t length, size_t *size) {
    const unsigned char *bytes = (const unsigned char *)text;
    unsigned char lead = bytes[0];
    *size = 1;

    if (lead < 0x80) {
        return lead;
    }

    size_t needed = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;

    if (lead < 0xC2 || lead > 0xF4 || length < needed) {
        return REPLACEMENT_CHARACTER;
    }

    uint32_t point = lead & (0x7Fu >> needed);

    for (size_t i = 1; i < needed; i++) {
        if ((bytes[i] & 0xC0) != 0x80) {
            return REPLACEMENT_CHARACTER;
        }

        point = point << 6 | (bytes[i] & 0x3Fu);
    }

    static const uint32_t smallest[] = {0, 0, 0x80, 0x800, 0x10000};
    bool surrogate = point >= 0xD800 && point <= 0xDFFF;

    if (point < smallest[needed] || point > 0x10FFFF || surrogate) {
        return REPLACEMENT_CHARACTER;
    }

    *size = needed;

    return point;
}

char *unicode_repair(const char *text, size_t length, size_t *repaired_length) {
    static const char replacement[] = "\xEF\xBF\xBD";
    size_t damaged = 0;
    size_t step;

    for (size_t i = 0; i < length; i += step) {
        damaged += unicode_decode(text + i, length - i, &step) == REPLACEMENT_CHARACTER && step == 1;
    }

    if (damaged == 0) {
        return NULL;
    }

    *repaired_length = length + damaged * 2;
    char *repaired = allocate(*repaired_length);
    size_t written = 0;

    for (size_t i = 0; i < length; i += step) {
        bool valid = unicode_decode(text + i, length - i, &step) != REPLACEMENT_CHARACTER || step > 1;
        size_t count = valid ? step : sizeof replacement - 1;
        memcpy(repaired + written, valid ? text + i : replacement, count);
        written += count;
    }

    return repaired;
}

typedef struct {
    uint32_t first;
    uint32_t last;
    uint32_t properties;
} Range;

static Range range_of(uint32_t point) {
    size_t low = 0;
    size_t high = COUNT(property_ranges);

    while (low < high) {
        size_t middle = (low + high) / 2;

        if (point > property_ranges[middle].last) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < COUNT(property_ranges) && point >= property_ranges[low].first) {
        return (Range){property_ranges[low].first, property_ranges[low].last, property_ranges[low].properties};
    }

    uint32_t first = low > 0 ? property_ranges[low - 1].last + 1 : 0;
    uint32_t last = low < COUNT(property_ranges) ? property_ranges[low].first - 1 : UINT32_MAX;

    return (Range){first, last, BREAK_OTHER};
}

static uint32_t properties_of(uint32_t point) {
    return point >= 0x20 && point < 0x7F ? BREAK_OTHER : range_of(point).properties;
}

static bool is_control(uint32_t break_class) {
    return break_class == BREAK_CONTROL || break_class == BREAK_CR || break_class == BREAK_LF;
}

static bool joins_hangul(uint32_t previous, uint32_t next) {
    switch (previous) {
    case BREAK_L:
        return next == BREAK_L || next == BREAK_V || next == BREAK_LV || next == BREAK_LVT;
    case BREAK_LV:
    case BREAK_V:
        return next == BREAK_V || next == BREAK_T;
    case BREAK_LVT:
    case BREAK_T:
        return next == BREAK_T;
    default:
        return false;
    }
}

// Whether two characters are one cluster whatever comes before them, except for control characters.
static bool always_joins(uint32_t previous, uint32_t next) {
    return next == BREAK_EXTEND || next == BREAK_ZWJ || next == BREAK_SPACINGMARK || previous == BREAK_PREPEND ||
           joins_hangul(previous, next);
}

size_t unicode_cluster(const char *text, size_t length) {
    if (length == 0) {
        return 0;
    }

    size_t size;
    uint32_t properties = properties_of(unicode_decode(text, length, &size));
    size_t end = size;
    uint32_t previous = properties & BREAK_MASK;
    size_t regional = previous == BREAK_REGIONAL_INDICATOR;
    bool pictograph = properties & PICTOGRAPH;
    bool pictograph_joined = false;
    bool consonant = properties & CONSONANT;
    bool linked = false;

    while (end < length) {
        properties = properties_of(unicode_decode(text + end, length - end, &size));
        uint32_t next = properties & BREAK_MASK;

        if (previous == BREAK_CR && next == BREAK_LF) {
            return end + size;
        }

        if (is_control(previous) || is_control(next)) {
            return end;
        }

        bool flag = next == BREAK_REGIONAL_INDICATOR && regional % 2 == 1;
        bool emoji_sequence = pictograph_joined && (properties & PICTOGRAPH);
        bool conjunct = consonant && linked && (properties & CONSONANT);

        if (!flag && !emoji_sequence && !conjunct && !always_joins(previous, next)) {
            return end;
        }

        pictograph_joined = pictograph && next == BREAK_ZWJ;
        pictograph = (properties & PICTOGRAPH) || (pictograph && next == BREAK_EXTEND);

        if (properties & CONSONANT) {
            consonant = true;
            linked = false;
        } else if (properties & LINKER) {
            linked = consonant;
        } else if (!(properties & CONJUNCT_EXTEND)) {
            consonant = false;
            linked = false;
        }

        regional = next == BREAK_REGIONAL_INDICATOR ? regional + 1 : 0;
        previous = next;
        end += size;
    }

    return end;
}

static bool stands_alone(uint32_t properties) {
    uint32_t break_class = properties & BREAK_MASK;

    return break_class == BREAK_OTHER || break_class == BREAK_LV || break_class == BREAK_LVT;
}

size_t unicode_simple(const char *text, size_t length, size_t limit, size_t *columns) {
    enum { MOST_PLAIN = 32 };
    Range range = {.first = 1};
    size_t end = 0;
    size_t width = 0;
    size_t plain_count = 0;
    *columns = 0;

    // Whether a character is one cluster is only known once the next one is, which has up to four bytes.
    for (size_t i = 0; i + 4 <= length;) {
        size_t size;
        uint32_t point = unicode_decode(text + i, length - i, &size);
        bool plain = point >= 0x20 && point < 0x7F;

        if (!plain && (point < range.first || point > range.last)) {
            range = range_of(point);
        }

        uint32_t properties = plain ? BREAK_OTHER : range.properties;

        if (!stands_alone(properties)) {
            break;
        }

        end = i;
        *columns += width;
        width = properties & WIDE ? 2 : 1;
        i += size;
        plain_count = plain ? plain_count + 1 : 0;

        if (i > limit || plain_count == MOST_PLAIN) {
            break;
        }
    }

    return end;
}

bool unicode_breaks(uint32_t before, uint32_t after) {
    uint32_t left = properties_of(before);
    uint32_t right = properties_of(after);
    uint32_t previous = left & BREAK_MASK;
    uint32_t next = right & BREAK_MASK;

    if (is_control(previous) || is_control(next)) {
        return previous != BREAK_CR || next != BREAK_LF;
    }

    // These depend on what comes before them.
    bool flag = previous == BREAK_REGIONAL_INDICATOR && next == BREAK_REGIONAL_INDICATOR;
    bool emoji_sequence = previous == BREAK_ZWJ && (right & PICTOGRAPH);
    bool conjunct = (left & (LINKER | CONJUNCT_EXTEND)) && (right & CONSONANT);

    return !flag && !emoji_sequence && !conjunct && !always_joins(previous, next);
}

bool unicode_is_control(uint32_t point) {
    return is_control(properties_of(point) & BREAK_MASK);
}

int unicode_width(const char *cluster, size_t length) {
    size_t size;
    uint32_t properties = properties_of(unicode_decode(cluster, length, &size));
    bool flag = (properties & BREAK_MASK) == BREAK_REGIONAL_INDICATOR && length > size;

    if ((properties & WIDE) || flag) {
        return 2;
    }

    // U+FE0F asks for the colour form of a symbol that is plain text by default.
    for (size_t i = size; (properties & PICTOGRAPH) && i < length; i += size) {
        if (unicode_decode(cluster + i, length - i, &size) == 0xFE0F) {
            return 2;
        }
    }

    return 1;
}

uint32_t unicode_fold(uint32_t point) {
    if (point < 0x80) {
        return point >= 'A' && point <= 'Z' ? point + 32 : point;
    }

    size_t low = 0;
    size_t high = COUNT(case_folds);

    while (low < high) {
        size_t middle = (low + high) / 2;

        if (point > case_folds[middle].from) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    bool found = low < COUNT(case_folds) && case_folds[low].from == point;

    return found ? case_folds[low].to : point;
}
