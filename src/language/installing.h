#pragma once

// Installs the languages that are missing, and then their servers. Once a day it also gets newer servers.
void start_installing(void);
// Also looks for newer servers now, and says how it went.
void install_servers(void);
void stop_installing(void);
