# headless-converter

MuseScore Studio's file import, engraving and export, compiled to WebAssembly.
You hand it a MusicXML or MuseScore file and get back SVG or PNG pages, MIDI,
MusicXML, a `.mscz` file, or measure and segment positions: the same files
`mscore -o` would write on the command line. The difference is that it runs
inside a browser tab or a Node.js process, so there's nothing to install and
no server involved.

## Why this exists

Suppose you want sheet music in a web page that looks the way it does in
MuseScore. Your choices are limited:

- **Run `mscore` on a server.** This works, but it means running a server with
  a full desktop MuseScore installation, and sending every score there.
- **[webmscore](https://github.com/LibreScore/webmscore)** compiles MuseScore to
  WebAssembly too, but it's built from MuseScore 3. MuseScore 4 changed a lot
  about engraving and MusicXML import, so webmscore's output doesn't match what
  people see in today's MuseScore.
- **MuseScore itself** doesn't ship its engine as a library, let alone one
  that runs on the web.

So this package takes the current MuseScore source and builds just the parts
needed for conversion: the importers, the engraving engine and the exporters.
Qt comes along, with a small platform plugin that does without a window system.
The result is one WebAssembly module that's wrapped in a worker script.

## What it doesn't do

- No PDF export, no audio, and no editing. Each request is a single
  conversion: a file goes in, files come out.
- It's big. The `.wasm` file is about 38 MB.
- WebAssembly memory grows but never shrinks. If a worker converts a lot of
  large scores, its memory stays at the size the largest one needed (see
  `memoryBytes` below).

## Version numbers

The package version is the MuseScore Studio release it's built from: 4.7.7 is
MuseScore Studio 4.7.7 plus the converter patches.

## License and source

The package is GPL-3.0-only (see `LICENSE.txt`). It's built from MuseScore
Studio's source, configured with `-DMUSESCORE_BUILD_CONFIGURATION=headless-converter`
(the converter code is in `src/web/headlessconverter`), and it statically links Qt
6.10.2 and HarfBuzz 12.3.0. The complete corresponding source (the MuseScore
tree plus the Qt and HarfBuzz sources) and build instructions are at
https://github.com/mstange/MuseScore/releases/tag/headless-converter-v4.7.7

If you bundle this package into something you distribute, such as a web app,
the GPL applies to that distribution too. That includes making the
corresponding source available.

The module embeds the fonts MuseScore engraves with (see `fonts/README.md` in
the MuseScore source tree). Most are under the SIL Open Font License. Their
license files are in `font-licenses/`, in one directory per font directory of
the source tree. FreeSans, FreeSerif and the MScore fonts have no license files
of their own there.

## Files

- `worker.mjs`: the worker script. This is the file you start.
- `headless-converter.mjs`, `headless-converter.wasm`: the Emscripten module that
  `worker.mjs` loads. Serve them from the same directory as `worker.mjs`, and
  serve the `.wasm` file as `application/wasm`.

## Using it

Start `worker.mjs` as a worker and send it messages. In a browser, it needs to
be a module worker:

```js
const worker = new Worker("/headless-converter/worker.mjs", { type: "module" });
worker.onmessage = ({ data: msg }) => {
    if (msg.type === "result") {
        const [svgPages, midi] = msg.outputs;
        // svgPages: one Uint8Array per page; midi: a Uint8Array
    } else if (msg.type === "error") {
        console.error(msg.message);
    }
};
worker.postMessage({
    id: 1,
    input: { format: "musicxml", data: musicXmlBytes },
    outputs: [{ format: "svg" }, { format: "mid" }],
});
```

In Node.js it's a `worker_threads` Worker, and messages arrive through
`worker.on("message", ...)`:

```js
import { Worker } from "node:worker_threads";
const worker = new Worker(new URL(import.meta.resolve("headless-converter/worker.mjs")));
```

The worker loads the WebAssembly module on the first request. It handles one
request at a time, in the order they arrive, and each request is independent
of the others. Keeping one worker around for many conversions saves you from
loading the module again each time.

### Requests

```js
{
  id,                 // anything; it's copied into the response
  input: {
    format,           // "mscz", "musicxml", "xml" or "mxl"
    data,             // Uint8Array: the file's contents
    name,             // optional: the score's name (a file name without suffix)
    style,            // optional: Uint8Array with a .mss style file, applied as `mscore -S` does
  },
  outputs: [          // what to produce, in this order
    { format },       // "mscz", "mid", "musicxml", "mpos" or "spos"
    { format: "svg", pages, trim },
    { format: "png", pages, dpi, trim },
  ],
}
```

- `pages`: 0-based page indexes. If you leave it out, you get all pages.
- `trim`: crops each page to its content, plus this margin in pixels, as
  `mscore -T` does. If you leave it out, you get the whole page.
- `dpi`: the PNG resolution, as `mscore -r` sets it. If you leave it out,
  MuseScore's default resolution is used.

### Responses

On success:

```js
{ type: "result", id, pageCount, outputs, memoryBytes }
```

`outputs[i]` is the result of the request's `outputs[i]`: a `Uint8Array`, or
for `svg` and `png` an array with one `Uint8Array` per requested page. The
buffers are transferred, not copied. Text formats such as SVG and MusicXML
are UTF-8; decode them with `TextDecoder` if you need a string.

`memoryBytes` is how much WebAssembly memory the module has after the
conversion. The worker reports it because a host can't measure it any other
way (in a browser, `performance.measureUserAgentSpecificMemory()` doesn't see
it either). If you keep a worker around, you can use this number to decide
when to replace it with a fresh one.

On failure:

```js
{ type: "error", id, code, message, fatal }
```

Usually this means the input couldn't be loaded or an export failed. The
worker is fine afterwards and will take the next request. If `fatal` is true,
though, the WebAssembly module itself broke (it failed to load or initialize,
or it aborted). In that case the worker exits, and requests you already sent
won't get a response. Start a new worker.

The worker also posts `{ type: "log", text }` for each line that MuseScore
writes to stdout or stderr. You can show these or ignore them.
