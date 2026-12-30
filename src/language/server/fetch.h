#pragma once

// Gets what is at the url into the file, so call it in the background. Returns NULL if that worked, or else an owned
// sentence with what the website or curl said.
char *fetch(const char *url, const char *file);
