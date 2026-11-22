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
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "global/types/bytearray.h"
#include "global/types/ret.h"
#include "global/types/retval.h"
#include "global/types/string.h"

namespace muse::modularity {
class IModuleSetup;
}

namespace mu::engraving {
class EngravingProject;
}

namespace mu::headlessconverter {
//! A loaded score. Owns the engraving project.
struct ConverterScore
{
    std::shared_ptr<engraving::EngravingProject> project;
};

//! Headless conversions on top of the engraving and import/export modules,
//! doing what NotationProject and ConverterController do for `mscore -o`,
//! minus the notation/project/GUI layers.
class HeadlessConverter
{
public:
    static HeadlessConverter* instance();

    muse::Ret init();

    //! format is the file suffix: "mscz", "musicxml", "xml" or "mxl".
    //! name is the file name without suffix; it becomes the score name (e.g. the SVG title).
    //! style: the contents of a .mss file to apply (as `mscore -S`), or empty.
    muse::RetVal<ConverterScore*> load(const std::string& format, const muse::ByteArray& data, const muse::String& name,
                                       const muse::ByteArray& style = muse::ByteArray());
    void destroy(ConverterScore* score);

    size_t pageCount(const ConverterScore* score) const;

    muse::RetVal<muse::ByteArray> saveMscz(ConverterScore* score);
    muse::RetVal<muse::ByteArray> exportMidi(ConverterScore* score);
    //! trimMargin >= 0: the page cropped to its content, plus that margin in pixels (as `mscore -T`);
    //! < 0: the whole page
    muse::RetVal<muse::ByteArray> exportSvg(ConverterScore* score, size_t pageIndex, int trimMargin);
    //! dpi <= 0: the default resolution (as `mscore -r`); trimMargin as for exportSvg
    muse::RetVal<muse::ByteArray> exportPng(ConverterScore* score, size_t pageIndex, float dpi, int trimMargin);
    muse::RetVal<muse::ByteArray> exportMusicXml(ConverterScore* score);
    //! The .mpos (measures) or .spos (segments) file
    muse::RetVal<muse::ByteArray> exportPositions(ConverterScore* score, bool segments);

private:
    muse::Ret loadMscz(engraving::EngravingProject& project, const muse::ByteArray& data, const muse::String& path,
                       const muse::ByteArray& style);
    muse::Ret importMusicXml(engraving::EngravingProject& project, const std::string& format, const muse::ByteArray& data,
                             const muse::String& path, const muse::ByteArray& style);

    bool m_inited = false;
    std::vector<std::unique_ptr<muse::modularity::IModuleSetup> > m_modules;
};
}
