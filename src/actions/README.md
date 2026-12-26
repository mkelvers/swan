# Actions

An action is something that Swan does on request. To add one, make a file with a function, and give that function to `ACTION`:

```c
#include "actions/action.h"

static void reload(void) {
    // What it does.
}

ACTION(reload);
```

It shows up in the command panel by itself. Its folder and file name are what the panel shows: `workspace/reload.c` is "workspace: reload". An underscore becomes a space.

`action` keeps the list of actions. `commanding` is the panel, which finds and runs them without knowing what they do.
