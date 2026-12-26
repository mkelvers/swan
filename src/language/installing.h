#pragma once

// Asks whether to download the server of the current file, if it is missing. Call it whenever another file is shown.
void offer_server(void);
// Downloads every server that is missing, and says how it went.
void install_servers(void);
void stop_installing(void);
