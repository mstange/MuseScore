/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2026 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

// C API of the headless converter. See js/worker.mjs for the JS side.
//
// Every function that can fail returns a heap-allocated mshc_result, to be
// released with mshc_result_free(). On failure, code != 0 and data holds a
// UTF-8 error message (not NUL-terminated; use size). A C++ exception out of
// MuseScore is such a failure too (the build catches exceptions: -fexceptions).

#include <cstdlib>
#include <cstring>
#include <cxxabi.h>
#include <exception>
#include <string>

#include <emscripten.h>

#include "headlessconverter.h"

using namespace muse;
using namespace mu::headlessconverter;

extern "C" {
struct mshc_result {
    int32_t code;
    uint32_t size;
    uint8_t* data;
    ConverterScore* score; // set by mshc_load()
};

static_assert(sizeof(mshc_result) == 16, "the JS side reads mshc_result as 4 x 32 bit");
}

static mshc_result* makeResult(const Ret& ret, const ByteArray& data = ByteArray(), ConverterScore* score = nullptr)
{
    ByteArray payload = ret ? data : ByteArray(ret.toString().c_str());

    mshc_result* r = static_cast<mshc_result*>(std::malloc(sizeof(mshc_result)));
    r->code = ret ? 0 : (ret.code() != 0 ? ret.code() : static_cast<int>(Ret::Code::UnknownError));
    r->size = static_cast<uint32_t>(payload.size());
    r->data = static_cast<uint8_t*>(std::malloc(payload.size() ? payload.size() : 1));
    std::memcpy(r->data, payload.constData(), payload.size());
    r->score = ret ? score : nullptr;
    return r;
}

static mshc_result* makeResult(const RetVal<ByteArray>& rv)
{
    return makeResult(rv.ret, rv.val);
}

//! The result of f(), or an error result naming the C++ exception it threw.
template<typename F>
static mshc_result* guarded(F f)
{
    try {
        return f();
    } catch (...) {
        const std::type_info* type = abi::__cxa_current_exception_type();  // only while handling it
        std::string text = "C++ exception ";
        int status = 0;
        char* demangled = type ? abi::__cxa_demangle(type->name(), nullptr, nullptr, &status) : nullptr;
        text += demangled ? demangled : type ? type->name() : "of unknown type";
        std::free(demangled);
        try {
            throw;
        } catch (const std::exception& e) {
            text += std::string(": ") + e.what();
        } catch (...) {
        }
        return makeResult(Ret(static_cast<int>(Ret::Code::UnknownError), text));
    }
}

extern "C" {
EMSCRIPTEN_KEEPALIVE
mshc_result* mshc_init()
{
    return guarded([&] {
        return makeResult(HeadlessConverter::instance()->init());
    });
}

//! format: "mscz", "musicxml", "xml" or "mxl"; name: file name without suffix (may be empty);
//! style: contents of a .mss file to apply (styleSize 0: none)
EMSCRIPTEN_KEEPALIVE
mshc_result* mshc_load(const char* format, const uint8_t* data, uint32_t size, const char* name, const uint8_t* style,
                       uint32_t styleSize)
{
    return guarded([&] {
        RetVal<ConverterScore*> rv = HeadlessConverter::instance()->load(format, ByteArray(data, size), String::fromUtf8(name),
                                                                    styleSize ? ByteArray(style, styleSize) : ByteArray());
        return makeResult(rv.ret, ByteArray(), rv.val);
    });
}

EMSCRIPTEN_KEEPALIVE
void mshc_destroy(ConverterScore* score)
{
    HeadlessConverter::instance()->destroy(score);
}

EMSCRIPTEN_KEEPALIVE
uint32_t mshc_page_count(ConverterScore* score)
{
    return static_cast<uint32_t>(HeadlessConverter::instance()->pageCount(score));
}

EMSCRIPTEN_KEEPALIVE
mshc_result* mshc_save_mscz(ConverterScore* score)
{
    return guarded([&] {
        return makeResult(HeadlessConverter::instance()->saveMscz(score));
    });
}

EMSCRIPTEN_KEEPALIVE
mshc_result* mshc_save_midi(ConverterScore* score)
{
    return guarded([&] {
        return makeResult(HeadlessConverter::instance()->exportMidi(score));
    });
}

//! pageIndex is 0-based; trimMargin >= 0: crop to the content plus that margin in pixels
EMSCRIPTEN_KEEPALIVE
mshc_result* mshc_save_svg(ConverterScore* score, uint32_t pageIndex, int32_t trimMargin)
{
    return guarded([&] {
        return makeResult(HeadlessConverter::instance()->exportSvg(score, pageIndex, trimMargin));
    });
}

//! pageIndex is 0-based; dpi <= 0: the default resolution; trimMargin as for mshc_save_svg
EMSCRIPTEN_KEEPALIVE
mshc_result* mshc_save_png(ConverterScore* score, uint32_t pageIndex, float dpi, int32_t trimMargin)
{
    return guarded([&] {
        return makeResult(HeadlessConverter::instance()->exportPng(score, pageIndex, dpi, trimMargin));
    });
}

EMSCRIPTEN_KEEPALIVE
mshc_result* mshc_save_musicxml(ConverterScore* score)
{
    return guarded([&] {
        return makeResult(HeadlessConverter::instance()->exportMusicXml(score));
    });
}

//! segments: 0 for the measures' positions (.mpos), 1 for the segments' (.spos)
EMSCRIPTEN_KEEPALIVE
mshc_result* mshc_save_positions(ConverterScore* score, int32_t segments)
{
    return guarded([&] {
        return makeResult(HeadlessConverter::instance()->exportPositions(score, segments != 0));
    });
}

EMSCRIPTEN_KEEPALIVE
void mshc_result_free(mshc_result* result)
{
    if (result) {
        std::free(result->data);
        std::free(result);
    }
}
}
