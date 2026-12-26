# How Swan fits together

Each folder is one subject. The files directly in here work across all of them.

```text
app         starts, stops and resizes Swan
running     keys and commands
typing      text that you type
mouse       clicks, dragging and scrolling
drawing     puts everything in the window together
sides       what is open on the left and right, which most of Swan uses
blinking    the cursor, and whether you are typing
searching   the bar to find something
```

When you press a key:

1. `platform/mac` gets it from macOS, and calls a function in `app.h`.
2. `running` or `typing` decides what it is for, such as the text, the find bar or the command panel.
3. That part changes what it keeps, and asks for the window to be drawn again.
4. `drawing` makes a `Frame`, which is a list of rectangles and characters, with the help of `view`.
5. `platform/mac` puts the frame on the screen.

So the system calls Swan through `app.h`, and Swan calls the system through `platform/platform.h`. Only `platform/mac` knows about macOS.
