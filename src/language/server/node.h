#pragma once

#include "language/syntax/languages.h"

// The Node that Swan runs servers from npm with. Returns NULL if there is none for this computer.
const ServerSource *node_source(void);
