# Swan

Swan is a fast code editor for the Mac, written in C. It draws its own text with Metal. Without any languages set up it is a plain text editor. Tree-sitter grammars and language servers are added on top, and typing never waits for them.

## Build

Swan needs macOS 14 or later, Apple's command line tools and [just](https://just.systems). The first build downloads its libraries and icons.

```sh
xcode-select --install
brew install just
just run
```

This builds `build/Swan.app` and opens it. Move it to your Applications folder to keep it.

## Add languages

Name the ones you want in `~/.swan/languages.toml`, and start Swan again:

```toml
languages = ["c", "json", "just", "objc", "svelte", "svg", "toml", "typescript"]
```

Swan installs the colours and the language server of each one. You can also [add a language that it doesn't know](docs/internals/languages.md#add-one-that-swan-doesnt-know).

## Change the settings

Run `settings: open` in the command panel to open `~/.swan/settings.toml`. Changes apply when you save it.

```toml
font_size = 13    # from 8 to 40
theme = "system"  # or "light" or "dark"
```

## Work on Swan

Turn on the Git hook once in your clone. It runs the tests before every push.

```sh
git config core.hooksPath .githooks
```

Close Swan before you run `just test` or push, because the tests don't run while it is open. [`docs/internals/`](docs/internals/) explains how the parts fit together.

## License

Swan is under the [MIT license](LICENSE). You can use it, change it and build on it, as long as you keep the copyright notice.

The Unicode data in it is under the [Unicode license](UNICODE-LICENSE.txt).
