#include "pairs.h"

char pairs_closing(char open) {
    switch (open) {
    case '(':
        return ')';
    case '[':
        return ']';
    case '{':
        return '}';
    case '"':
    case '\'':
    case '`':
        return open;
    default:
        return 0;
    }
}
