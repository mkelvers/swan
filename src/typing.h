#pragma once

#include <stdint.h>

// Call it after the text, the selection or the focus may have changed, with the revision from before.
void refresh(uint64_t revision_before);
void stop_typing(void);

