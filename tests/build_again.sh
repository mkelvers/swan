#!/bin/sh
# A debug run builds in the same checkout while tests read these files, so what is the same has to stay in place.
set -eu
places() { find build/icons build/keys build/recipes build/shaders build/themes -exec stat -f '%i %N' {} + | sort; }
before=$(places)
just data file-icons
[ "$(places)" = "$before" ]
