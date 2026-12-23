# kalkülBASIC and Plankton: web site

The pages at https://vanishingcrystals.github.io/kalkulbasic/

The manual, the command reference, the runtime notes, the examples and the
Plankton help are made from the sources of
[kalkülBASIC](https://github.com/vanishingcrystals/kalkulbasic) and
[Plankton](https://github.com/vanishingcrystals/plankton). Edit them there, then
build the site again:

```
npm install marked
node source/make.mjs ../kalkulbasic ../plankton
```

| | |
|---|---|
| `source/pages` | the front page, Plankton, Download and the page for wrong addresses |
| `source/samples` | the programs on the front page |
| `source/output` | what the example programs print, recorded with `kbc -run` |
| `source/style.css` | the style sheet; its colours are Plankton's |
| `source/kb.js` | syntax colouring, used by the build and by the edit window |
| `source/kbc.js`, `source/window.js` | the edit window on the front page |
| `source/signs.py` | draws the fonts with ⇒ ∀ ∃ ∈ and the other signs |
| `source/kbc-wasm.sh` | builds `js/kbc.wasm` from the kbc sources |

After a new release, change the version numbers in `source/pages` and build
`js/kbc.wasm` again.

The lettering is Routed Gothic by Darren Embry, the text TeX Gyre Heros by GUST
and the code Courier Prime by Quote-Unquote Apps. Their licences are in `fonts`.
Everything else is under the MIT licence, as kalkülBASIC is.
