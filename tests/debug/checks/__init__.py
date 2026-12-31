"""Each check compares what Swan says with an answer that Swan has no part in."""

from checks.colors import check_colors
from checks.commands import check_commands
from checks.drawing import check_drawing, check_icons
from checks.editing import check_editing, check_recovery
from checks.git import check_changes_list, check_marks
from checks.search import check_search
from checks.server import check_server
from checks.sidebar import check_file_actions, check_outside_changes, check_sidebar
from checks.speed import check_speed

# Listed in every summary, so that a pass doesn't seem to cover these.
NEEDS_THE_APP = {
    "keyboard layouts and real input methods": "keys come from a fixed layout, and composed text from the script",
    "the pointer, focus rings and full screen": "the window never shows, so the system draws none of it",
    "how tabs, menus, popups, notes, scroll bars and the lower rows of a long sidebar look": "no check compares their places and colours yet, but `get` with `picture` shows them",
    "smoothness and time until pixels show": "frames are drawn into a picture that no display waits for",
    "real dialogs, the Trash and the clipboard of macOS": "a script answers dialogs, and the others are stand-ins of the run",
    "what macOS does with a key or a menu item": "hiding, minimizing and full screen would reach other apps, so they are refused",
    "opening files from Finder and other apps": "the program isn't registered with the system",
    "accessibility and VoiceOver": "nothing asks the hidden window",
    "signing, icons and the app bundle": "only the code is built",
}
# True if the check changes files. False if it only reads, and can use the project where it is.
CHECKS = [
    ("sidebar", check_sidebar, False), ("outside changes", check_outside_changes, True), ("file actions", check_file_actions, True),
    ("icons", check_icons, False), ("line marks", check_marks, True), ("changes list", check_changes_list, True), ("colours", check_colors, False),
    ("drawing", check_drawing, False), ("search", check_search, False), ("editing", check_editing, True), ("server", check_server, False),
    ("recovery", check_recovery, False), ("speed", check_speed, False), ("commands", check_commands, True),
]
