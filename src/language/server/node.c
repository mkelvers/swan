#include "node.h"

#include "platform/platform.h"

#include <string.h>

#define VERSION "26.15.1"
#define SOURCE(system, sum)                                                                                            \
    {                                                                                                                  \
        .name = "node", .version = VERSION, .checksum = sum,                                                           \
        .url = "https://nodejs.org/dist/v" VERSION "/node-v" VERSION "-" system ".tar.gz",                             \
        .program = "node-v" VERSION "-" system "/bin/node",                                                            \
    }

// The checksums are in https://nodejs.org/dist/v26.15.1/SHASUMS256.txt.
static const struct {
    const char *platform;
    ServerSource source;
} nodes[] = {
    {"mac-arm64", SOURCE("darwin-arm64", "61736b6519adcc3142aba5a7cffe0763cd750f96b58a27ea4c95f109d9fe6515")},
    {"mac-x64", SOURCE("darwin-x64", "e03baed9ebdf74d98987bff133984d3546458ace517fe6669c6e995ff0c61a32")},
};

const ServerSource *node_source(void) {
    for (size_t i = 0; i < sizeof nodes / sizeof *nodes; i++) {
        if (strcmp(nodes[i].platform, platform_name()) == 0) {
            return &nodes[i].source;
        }
    }

    return NULL;
}
