# site

The source of ui.moxy.codes: a home page, the tutorials in `docs/tutorial/`,
the reference in `docs/`, and a 404. Static HTML, one stylesheet, one small
script, no fonts, no analytics, nothing loaded from another origin. It reads
as a sibling of moxy.codes: the same tokens, type, code panels and highlighter.

## Build

```sh
make site                                    # from the repository root
../moxy/build/moxy site/build.mxys [outdir]  # the same; the default outdir is site/dist
```

The generator is a MoxyScript. It includes the markdown renderer, the code
highlighter, the code panel and the PNG writer from moxy.codes' generator in the
sibling checkout, `../moxy/site` (see `sibling.mxy`), so it needs that checkout,
which ui already needs for its compiler. The stylesheets are copies, in `style/`.

The home page reads `examples/hello.mxy` and `examples/counter.mxy` when it is
built, and every screenshot comes from `docs/images/`. The build fails if a
` ```mxy ` block in a tutorial is not, character for character, in a file under
`examples/`, so the tutorials can't drift from programs that build.

## Check

```sh
../moxy/build/moxy site/check/serve.mxys [port]  # dist/ on http://127.0.0.1:4174
../moxy/build/moxy site/check/links.mxys         # every internal link, fragment and asset
```

Both resolve URLs with moxy's `site/check/resolve.mxy`, which maps a path to a
file the way the moxy.codes Caddy block does: the file, its `index.html`, or
the path with `.html` added, and `404.html` for anything else.

## Serving

Serve `site/dist` as static files from the domain root, with the same rules as
moxy.codes: `try_files {path} {path}/ {path}.html`, `404.html` for missing
pages, `/assets/*` cached forever (every file there has a content hash in its
name), and pages revalidated on each request. The pages carry their own
Content-Security-Policy in a meta tag.

## Screenshots

`docs/images/*.png` are captures of the example windows on macOS, at 2x. To
retake one, build the example, run it, and capture only its window:
`screencapture -x -o -l<window id> docs/images/<name>.png`, with the id from
`CGWindowListCopyWindowInfo` for the process.

## Layout

| Path | What |
|---|---|
| `build.mxys` | entry point |
| `config.mxy` | paths, URLs, the version from `moxy.yaml` |
| `sibling.mxy` | what comes from `../moxy/site` |
| `layout/` | the document shell, header and footer |
| `home/` | the home page, one file per section |
| `docs/` | markdown pages, sidebar order (`nav.mxy`), links, screenshots, the examples check |
| `pixel/` | the "moxy ui" wordmark and favicon, in moxy.codes' pixel font |
| `assets/` | fingerprinted CSS, JS and PNGs under `/assets/` |
| `util/` | writing files |
| `client/site.js` | the theme switch and the 404 page's path |
| `style/` | the stylesheet, concatenated in the order `assets/index.mxy` lists |
| `check/` | the local server and the link checker |
