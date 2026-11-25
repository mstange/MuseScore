// SPDX-License-Identifier: GPL-3.0-only
// MuseScore-Studio-CLA-applies
//
// MuseScore Studio
// Music Composition & Notation
//
// Copyright (C) 2026 MuseScore Limited and others
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 3 as
// published by the Free Software Foundation.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

// Worker entry point of the headless converter: the converter as a program that
// answers conversion requests, much as `mscore -o` answers its command line.
// Runs as a module Web Worker or a Node.js worker_threads Worker. The message
// protocol is described in README.md.

import createHeadlessConverter from "./headless-converter.mjs";

const isNode = typeof process !== "undefined" && process.versions?.node !== undefined;
const port = isNode ? (await import("node:worker_threads")).parentPort : self;

function post(message, transfer = []) {
    port.postMessage(message, transfer);
}

function log(text) {
    post({ type: "log", text });
}

// An error the converter reported; the module stays usable.
class ConversionError extends Error {
    constructor(code, message) {
        super(message);
        this.code = code;
    }
}

let modulePromise = null;

function getModule() {
    modulePromise ??= (async () => {
        const module = await createHeadlessConverter({ print: log, printErr: log });
        takeResult(module, module._mshc_init());
        return module;
    })();
    return modulePromise;
}

// Reads and frees an mshc_result (4 x 32 bit: code, size, data, score).
function takeResult(m, resultPtr) {
    const [code, size, dataPtr, scorePtr] = m.HEAPU32.slice(resultPtr >> 2, (resultPtr >> 2) + 4);
    const data = m.HEAPU8.slice(dataPtr, dataPtr + size);
    m._mshc_result_free(resultPtr);
    if (code !== 0) {
        throw new ConversionError(code, new TextDecoder().decode(data));
    }
    return { data, scorePtr };
}

function withBytes(m, bytes, f) {
    if (!bytes || bytes.length === 0) {
        return f(0, 0);
    }
    const ptr = m._malloc(bytes.length);
    try {
        m.HEAPU8.set(bytes, ptr);
        return f(ptr, bytes.length);
    } finally {
        m._free(ptr);
    }
}

function withString(m, s, f) {
    const ptr = m.stringToNewUTF8(s);
    try {
        return f(ptr);
    } finally {
        m._free(ptr);
    }
}

function load(m, { format, data, name = "", style }) {
    return withString(m, format, formatPtr =>
        withString(m, name, namePtr =>
            withBytes(m, data, (dataPtr, dataSize) =>
                withBytes(m, style, (stylePtr, styleSize) =>
                    takeResult(m, m._mshc_load(formatPtr, dataPtr, dataSize, namePtr, stylePtr, styleSize)).scorePtr))));
}

const PAGED_FORMATS = new Set(["svg", "png"]);

function exportOne(m, score, format, page, options) {
    switch (format) {
    case "mscz": return m._mshc_save_mscz(score);
    case "mid": return m._mshc_save_midi(score);
    case "musicxml": return m._mshc_save_musicxml(score);
    case "mpos": return m._mshc_save_positions(score, 0);
    case "spos": return m._mshc_save_positions(score, 1);
    case "svg": return m._mshc_save_svg(score, page, options.trim ?? -1);
    case "png": return m._mshc_save_png(score, page, options.dpi ?? 0, options.trim ?? -1);
    }
    throw new ConversionError(-1, `unknown output format "${format}"`);
}

function convert(m, { input, outputs }) {
    const score = load(m, input);
    try {
        const pageCount = m._mshc_page_count(score);
        const results = outputs.map(output => {
            const { format } = output;
            if (!PAGED_FORMATS.has(format)) {
                return takeResult(m, exportOne(m, score, format, 0, output)).data;
            }
            const pages = output.pages ?? Array.from({ length: pageCount }, (_, i) => i);
            return pages.map(page => takeResult(m, exportOne(m, score, format, page, output)).data);
        });
        return { pageCount, outputs: results };
    } finally {
        m._mshc_destroy(score);
    }
}

async function handle(request) {
    const { id } = request;
    let m;
    try {
        m = await getModule();
        const result = convert(m, request);
        const transfer = result.outputs.flat().map(bytes => bytes.buffer);
        post({ type: "result", id, ...result, memoryBytes: m.HEAPU8.buffer.byteLength }, transfer);
    } catch (e) {
        if (e instanceof ConversionError) {
            post({ type: "error", id, code: e.code, message: e.message });
            return;
        }
        // The wasm module aborted, failed to load or init, or this file has a bug:
        // the module's state is unknown, so this worker answers no more requests.
        post({ type: "error", id, code: -1, message: String(e?.stack ?? e), fatal: true });
        if (isNode) {
            process.exit(1);
        } else {
            self.close();
        }
    }
}

// One request at a time: each runs to completion on the wasm module.
let queue = Promise.resolve();
function onRequest(request) {
    queue = queue.then(() => handle(request));
}

if (isNode) {
    port.on("message", onRequest);
} else {
    port.onmessage = event => onRequest(event.data);
}
