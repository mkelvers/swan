# Language

Swan understands code in two ways:

- `syntax` reads the code itself, for its colours. [More about it](../../docs/tree-sitter.md)
- `server` asks a language server, which is a separate program that knows about the whole project. [More about it](../../docs/language-servers.md)

The files directly in here are what you see of the language server:

```text
suggesting   the list of suggestions while you type
information  notes about a word, and problems in the code
definitions  going to where something is defined, and back
previewing   a definition that is in another file
```

`syntax` and `server` don't know about these files. To add a language, see [languages](../../docs/languages.md).
