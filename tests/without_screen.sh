#!/bin/sh
# Usage: without_screen.sh command...
set -eu

# AppKit prints a line for each service that it can't find.
export CFLOG_FORCE_DISABLE_STDERR=1

# Without dirhelper, macOS finds no cache for shaders and compiles them at each start, which takes half a second.
exec /usr/bin/sandbox-exec -p '(version 1)
(allow default)
(deny mach-lookup)
(allow mach-lookup
    (global-name "com.apple.FSEvents")
    (global-name "com.apple.bsd.dirhelper")
    (global-name "com.apple.pasteboard.1")
    (global-name "com.apple.system.opendirectoryd.libinfo")
    (xpc-service-name "com.apple.MTLCompilerService"))
(deny appleevent-send)
(deny lsopen)
(deny job-creation)
(deny distributed-notification-post)
(deny user-preference-write)' "$@"
