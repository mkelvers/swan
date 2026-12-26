# Text

`buffer.h` is where to begin. A place in the text is a number of bytes from its start.

The text isn't one long string. It is a tree of small pieces, so typing in a large file only changes a few of them. A copy of the text shares its pieces with the original, which makes copies cheap. Undo, saving and colours all rely on that.

```text
buffer      reads and changes the text, and finds its lines
pieces      the tree
difference  finds what changed between two versions
undo        keeps earlier versions
places      remembers places in long lines, so that finding a column stays fast
walk        moves by characters and words
unicode     what counts as one character, and how wide it is
allocate    memory, and what happens when there is none left
```

Nothing here may use anything else in Swan. `just unicode` makes `unicode_tables.h`, so don't change it by hand.
