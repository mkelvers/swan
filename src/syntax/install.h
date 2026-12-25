#pragma once

// Installs what languages.toml has and this computer hasn't, one at a time in the background.
void install_languages(void (*installed)(void));
