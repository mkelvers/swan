#pragma once

#include <stdint.h>

// Brings everything up to date after the left side may have changed from the revision given.
void refresh(uint64_t revision_before);
void stop_typing(void);

