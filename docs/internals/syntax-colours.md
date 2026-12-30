---
title: Syntax colours
description: How Swan colours code with Tree-sitter without slowing down typing.
---

# Syntax colours

Colours should appear with the letter you type, but parsing a large file takes too long to do on every key press. Swan uses Tree-sitter to parse only what changed, and moves to the background when even that is too slow. The code is in `src/language/syntax/`. To add a language, see [languages.md](languages.md).

After an edit, Swan shifts the colours it already has and gives Tree-sitter 1 ms on the main thread. That is enough for most files. Otherwise the background starts that parse over, with the same old tree. Continuing it would save the first millisecond, but then Tree-sitter can recover from broken code in another way, and the same file would not always get the same colours. The background parses again if the text has changed by the time it is done.

Telling Tree-sitter about an edit takes time for every node that was removed, up to a second when most of a huge file is deleted. So if an edit removes many nodes, Swan first parses around what is gone: the old tree still has it, and the parser gets the text with a hole of the same size that it skips. The new tree has nothing in the hole, so telling Tree-sitter that it closes is quick. A normal parse follows, because a few grammars look at columns or at where a range begins, and because Tree-sitter counts the hole when it weighs up broken code. Until that is done, the colours come from the first of the two.

If there is no time for either, the background moves its own copy of the old tree, as Swan does itself after other edits, and parses that. The tree that gives the colours stays with the text it belongs to, and Swan looks them up on both sides of the gap. Small edits elsewhere are made in both texts, so that the gap stays as small as it was. An edit at the gap, or another large one, makes it reach over all that differs, and what is in between has no colours until the parse is done.

Broken code can keep Tree-sitter busy for minutes, for example when a stray quote turns a megabyte of text into code. So an edit stops the running parse if it brings the text closer to the one parsed last, as undoing or deleting a typo does. The text itself is closest, then an older one, then one with something removed, and one with something added is furthest. If both have something added, or both something removed, the older of the two is closer. An edit can come closer only a few times in a row, so a parse soon gets to finish.

Typing on never stops a parse, however long it takes. Some large files are slow to parse after every key, and would get no new colours while you type.

If the typo stays, nothing would stop its parse. So one ends after ten seconds, and one more for each megabyte, which is several times what the slowest real files take. The old colours then stay and move along with the text, as they do during any parse, and the next edit tries again. A file that opens with such a typo in it has no colours until then.

The whole file is parsed, but colours are only looked up near the screen, in blocks of 50 lines. Very long lines are looked up in smaller pieces, because one minified line can hold the whole file. This follows [Zed's approach](https://github.com/zed-industries/zed/blob/51241d4560e98778bbf56a645655652b45993e96/crates/language/src/buffer.rs#L1868).

Tree-sitter compiles the colour rules of a language before it can use them, which takes 40 ms for Objective-C. Nothing keeps the result between two starts. So Swan loads all your languages in the background while it makes its window, which takes longer. Their grammars are loaded one after another, because macOS can take 100 ms to check one that is new to it, and the main thread would have to wait for all that are ahead of its own. All twenty of Swan's languages together take almost 20 MB, also those that you don't use then. One that you described yourself waits until a file needs it, because a grammar that crashes would otherwise keep Swan from starting. If a file needs one that isn't done, the main thread compiles it too and doesn't wait, so that the file never shows without its colours.

Files over 64 MB get no colours. A syntax tree takes about 30 times the memory of its text, so a 64 MB file already needs about 2 GB.

## Code inside other code

HTML has CSS and JavaScript in it, and Markdown can have any language. The colour rules mark such code, and Swan parses it with a grammar of its own.

Most of it is short, and every paragraph of Markdown counts as such code. Swan keeps the trees of what it showed lately and finds them by the text they were made from. So an edit only has to parse the paragraph that it is in, and nothing has to follow the others as they move. All open files share one limit for them, because people leave many files open. The ones used longest ago go first, but never what the last frame showed, or a full screen would lose its colours with every key. So `app_draw` tells when a frame is done. The main thread starts no more parses once it has spent 1.5 ms on them in a frame, and what is left goes to the background. That is enough for a page of ordinary Markdown. A key that has to know what it is in, such as a bracket, doesn't wait for the background, or the wrong text could stay in the file. A file that comes into sight again keeps the colours it had until its code is parsed again.

Parsing all of a longer piece after each edit would be slow, so that gets its own tree, which follows edits in the same way as the file's. Pairs, comments and strings follow the language at the cursor.

Code can be inside code that is inside code, such as CSS in HTML in Markdown. Swan limits the depth, because a file could go on for ever.

## Finding the change

Tree-sitter has to know which range changed, but undo swaps in an older version of the text and has no edit to report. Swan stores text as a tree, and versions share the parts that are the same. Comparing two versions skips those parts and finds the range in about a microsecond, even in a 1 GB file. Typing, pasting and undo all work this way.

## Installing grammars

Swan has no grammars built in. It clones and compiles the ones in your list the first time it starts with them, so the app stays small and you can add any language. The compiled parser is moved into place last, so an interrupted install starts over.

Grammars are native code in Swan's own process. A bad one can crash Swan or do anything that Swan can. WebAssembly would prevent that, but its runtime would be larger than all of Swan.

If Swan is ever signed for distribution, it needs the entitlement `com.apple.security.cs.disable-library-validation`, or macOS will refuse to load the parsers.
