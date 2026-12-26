# Documents

Some names here are alike, because deciding what to do is apart from reading and writing the file:

| Decides, and asks you | Reads and writes |
| --- | --- |
| `opening`, `saving` | `document` |
| `recovering` | `recovery` |

`document` and `recovery` don't know about the rest of Swan. Writing happens in the background while you keep typing, so they work on a copy of the text.

`recovering` keeps unsaved text in a separate file, in case Swan crashes. The next start offers it back.

`starting` is what you see while no document is open. It also remembers the folder that you opened.
