#pragma once

// Also gets newer servers, but only once a day.
void start_installing(void);
// Looks for newer servers even if that was done today, and says how it went.
void install_servers(void);
void stop_installing(void);
