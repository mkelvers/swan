#pragma once

// Reads the settings file, and follows it from then on.
void start_settings(void);
// Applies the file if it has changed.
void check_settings(void);
// Makes a new file if there is none.
void open_settings(void);
// Changes the size of the text at once, and the file soon after.
void zoom_to(float size);
// Changes the file now if it has to be.
void save_zoom(void);
void stop_settings(void);
