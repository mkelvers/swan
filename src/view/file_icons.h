#pragma once

// Returns the name of a file in the icons folder of Swan's resources, which is valid until stop_file_icons.
const char *file_icon(const char *name);
void stop_file_icons(void);
