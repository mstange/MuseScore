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
#include "headlessconverter.h"

#include <QBuffer>
#include <QGuiApplication>
#include <QtPlugin>

#include "global/defer.h"
#include "global/globalmodule.h"
#include "global/io/buffer.h"
#include "global/io/ifilesystem.h"
#include "global/modularity/ioc.h"
#include "draw/drawmodule.h"

#include "engraving/engravingmodule.h"
#include "engraving/engravingerrors.h"
#include "engraving/engravingproject.h"
#include "engraving/compat/engravingcompat.h"
#include "engraving/dom/instrtemplate.h"
#include "engraving/dom/masterscore.h"
#include "engraving/infrastructure/localfileinfoprovider.h"
#include "engraving/infrastructure/mscreader.h"
#include "engraving/infrastructure/mscwriter.h"
#include "engraving/rw/inoutdata.h"

#include "importexport/imagesexport/imagesexportmodule.h"
#include "importexport/imagesexport/iimagesexportconfiguration.h"
#include "importexport/imagesexport/internal/pngwriter.h"
#include "importexport/imagesexport/internal/svgwriter.h"
#include "importexport/midi/imidiconfiguration.h"
#include "importexport/midi/internal/midiexport/exportmidi.h"
#include "importexport/midi/midimodule.h"
#include "importexport/musicxml/internal/export/exportmusicxml.h"
#include "importexport/musicxml/internal/import/importmusicxml.h"
#include "importexport/musicxml/musicxmlmodule.h"

#include "notation/internal/positionswriter.h"

#include "log.h"

Q_IMPORT_PLUGIN(HeadlessIntegrationPlugin)

using namespace muse;
using namespace mu::engraving;
using namespace mu::headlessconverter;

static constexpr IApplication::RunMode RUN_MODE = IApplication::RunMode::ConsoleApp;

namespace {
//! Names the score like NotationProject::displayName() and ProjectFileInfoProvider do:
//! imported files keep their suffix (e.g. "song.musicxml"), MuseScore files don't
class ConverterFileInfoProvider : public LocalFileInfoProvider
{
public:
    ConverterFileInfoProvider(const io::path_t& path, bool isImported)
        : LocalFileInfoProvider(path), m_isImported(isImported) {}

    String displayName() const override
    {
        return fileName(/*includingExtension*/ m_isImported).toString();
    }

    bool isNewlyCreated() const override
    {
        return m_isImported;
    }

private:
    bool m_isImported = false;
};
}

HeadlessConverter* HeadlessConverter::instance()
{
    static HeadlessConverter converter;
    return &converter;
}

Ret HeadlessConverter::init()
{
    if (m_inited) {
        return make_ok();
    }

    // QtGui (fonts, painting) needs a platform; see headlessplatform.h
    qputenv("QT_QPA_PLATFORM", "headless");

    static int argc = 1;
    static char arg0[] = "headless-converter";
    static char* argv[] = { arg0, nullptr };
    new QGuiApplication(argc, argv); // lives as long as the module

    QCoreApplication::setApplicationName("MuseScore4");
    QCoreApplication::setOrganizationName("MuseScore");
    QCoreApplication::setOrganizationDomain("musescore.org");

    m_modules.push_back(std::make_unique<GlobalModule>());
    m_modules.push_back(std::make_unique<draw::DrawModule>());
    m_modules.push_back(std::make_unique<EngravingModule>());
    m_modules.push_back(std::make_unique<mu::iex::musicxml::MusicXmlModule>());
    m_modules.push_back(std::make_unique<mu::iex::midi::MidiModule>());
    m_modules.push_back(std::make_unique<mu::iex::imagesexport::ImagesExportModule>());

    // Same order as ConsoleApp::setup()
    for (auto& m : m_modules) {
        m->registerResources();
    }
    for (auto& m : m_modules) {
        m->registerExports();
    }
    for (auto& m : m_modules) {
        m->resolveImports();
    }
    for (auto& m : m_modules) {
        m->registerApi();
    }
    for (auto& m : m_modules) {
        m->onPreInit(RUN_MODE);
    }
    for (auto& m : m_modules) {
        m->onInit(RUN_MODE);
    }
    for (auto& m : m_modules) {
        m->onAllInited(RUN_MODE);
    }
    for (auto& m : m_modules) {
        m->onStartApp();
    }

    // Instrument templates; done by notation's InstrumentsRepository in the app
    clearInstrumentTemplates();
    if (!loadInstrumentTemplates(":/engraving/instruments/instruments.xml")) {
        return make_ret(Ret::Code::InternalError, std::string("could not load instruments.xml"));
    }
    if (!loadInstrumentTemplates(":/engraving/instruments/orders.xml")) {
        return make_ret(Ret::Code::InternalError, std::string("could not load orders.xml"));
    }

    // What the app's first event loop iteration would do
    QCoreApplication::processEvents();

    m_inited = true;
    return make_ok();
}

//! As NotationProject::doLoad and doImport with OpenParams::stylePath
static void loadStyle(MasterScore* score, const ByteArray& style)
{
    if (style.empty()) {
        return;
    }
    ByteArray styleCopy = style;
    io::Buffer buffer(&styleCopy);
    score->loadStyle(buffer);
}

RetVal<ConverterScore*> HeadlessConverter::load(const std::string& format, const ByteArray& data, const String& name,
                                           const ByteArray& style)
{
    IF_ASSERT_FAILED(m_inited) {
        return RetVal<ConverterScore*>::make_ret(Ret::Code::InternalError, "not initialized");
    }

    const String path = u"/scores/" + (name.isEmpty() ? String(u"score") : name) + u"." + String::fromStdString(format);

    std::shared_ptr<EngravingProject> project = EngravingProject::create(modularity::globalCtx());
    project->setFileInfoProvider(std::make_shared<ConverterFileInfoProvider>(path, format != MSCZ));

    Ret ret;
    if (format == MSCZ) {
        ret = loadMscz(*project, data, path, style);
    } else if (format == "musicxml" || format == "xml" || format == "mxl") {
        ret = importMusicXml(*project, format, data, path, style);
    } else {
        ret = make_ret(Err::FileUnknownType, path);
    }

    if (!ret) {
        return RetVal<ConverterScore*>::make_ret(ret);
    }

    // ConverterController makes the project current (GlobalContext::setCurrentProject), which
    // marks the master score as open; this is saved in the mscz
    project->masterScore()->setIsOpen(true);

    return RetVal<ConverterScore*>::make_ok(new ConverterScore { project });
}

Ret HeadlessConverter::loadMscz(EngravingProject& project, const ByteArray& data, const String& path, const ByteArray& style)
{
    // As NotationProject::doLoad

    ByteArray dataCopy = data;
    io::Buffer buffer(&dataCopy);

    MscReader::Params params;
    params.device = &buffer;
    params.filePath = path;
    params.mode = MscIoMode::Zip;

    MscReader reader(params);
    Ret ret = reader.open();
    if (!ret) {
        return ret;
    }

    rw::ReadInOutData inOutData;
    ret = project.loadMscz(reader, &inOutData, false);
    if (!ret) {
        return ret;
    }

    //! NOTE Scores older than 4.0 are migrated by the project module (ProjectMigrator), which this
    //! converter doesn't have: they would be laid out differently than in MuseScore Studio.
    if (project.mscVersion() < 400) {
        return make_ret(Ret::Code::NotSupported,
                        "scores saved with MuseScore before 4.0 are not supported (mscVersion "
                        + std::to_string(project.mscVersion()) + ")");
    }

    MasterScore* masterScore = project.masterScore();
    masterScore->lockUpdates(true);

    ret = project.setupMasterScore(false);
    if (!ret) {
        masterScore->lockUpdates(false);
        return ret;
    }

    loadStyle(masterScore, style);

    compat::EngravingCompat::doPreLayoutCompatIfNeeded(masterScore);

    masterScore->updateCapo(/* ignoreNotationUpdate */ true);

    masterScore->lockUpdates(false);
    masterScore->setLayoutAll();
    masterScore->update();

    compat::EngravingCompat::doPostLayoutCompatIfNeeded(masterScore);

    // As MasterNotation::setMasterScore
    masterScore->updateSwing();

    return make_ok();
}

Ret HeadlessConverter::importMusicXml(EngravingProject& project, const std::string& format, const ByteArray& data, const String& path,
                                 const ByteArray& style)
{
    // The MusicXML importer reads from a path; on wasm, the file system is in memory (MemFileSystem)
    auto fileSystem = modularity::globalIoc()->resolve<io::IFileSystem>("headlessconverter");
    Ret ret = fileSystem->writeFile(path, data);
    if (!ret) {
        return ret;
    }
    DEFER {
        fileSystem->remove(path);
    };

    // As NotationProject::doImport
    ScoreLoad sl;
    MasterScore* score = project.masterScore();

    loadStyle(score, style);

    score->checkChordList();

    Err err = format == "mxl"
              ? mu::iex::musicxml::importCompressedMusicXml(score, path, false)
              : mu::iex::musicxml::importMusicXml(score, path, false);
    if (err != Err::NoError) {
        return make_ret(err, path);
    }

    ret = project.setupMasterScore(false);
    if (!ret) {
        return ret;
    }

    score->setMetaTag(u"originalFormat", String::fromStdString(format));

    // As MasterNotation::setMasterScore
    score->updateSwing();

    return make_ok();
}

void HeadlessConverter::destroy(ConverterScore* score)
{
    delete score;
}

size_t HeadlessConverter::pageCount(const ConverterScore* score) const
{
    return score->project->masterScore()->pages().size();
}

RetVal<ByteArray> HeadlessConverter::saveMscz(ConverterScore* score)
{
    // As NotationProject::doSave and EngravingProject::writeMscz

    ByteArray data;
    io::Buffer buffer(&data);
    buffer.open(io::IODevice::WriteOnly);

    MscWriter::Params params;
    params.device = &buffer;
    params.filePath = score->project->fileInfoProvider()->path();
    params.mainFileName = score->project->fileInfoProvider()->fileName(false).toString() + u".mscx";
    params.mode = MscIoMode::Zip;

    MscWriter writer(params);
    Ret ret = writer.open();
    if (!ret) {
        return RetVal<ByteArray>::make_ret(ret);
    }

    //! NOTE NotationProject also writes audiosettings.json and viewsettings.json; those come
    //! from the notation/project modules and are not written here. MuseScore Studio uses
    //! defaults when they are missing.
    bool ok = score->project->writeMscz(writer, /* createThumbnail */ true);
    writer.close();

    if (!ok || writer.hasError()) {
        return RetVal<ByteArray>::make_ret(Ret::Code::InternalError, "failed to write mscz");
    }

    return RetVal<ByteArray>::make_ok(data);
}

RetVal<ByteArray> HeadlessConverter::exportMidi(ConverterScore* score)
{
    // As NotationMidiWriter::write

    auto config = modularity::globalIoc()->resolve<mu::iex::midi::IMidiImportExportConfiguration>("headlessconverter");
    Score* s = score->project->masterScore();

    QByteArray qdata;
    QBuffer buf(&qdata);
    buf.open(QIODevice::WriteOnly);

    mu::iex::midi::ExportMidi exportMidi(s);
    if (!exportMidi.write(&buf, config->isExpandRepeats(), config->isMidiExportRpns(), s->synthesizerState())) {
        return RetVal<ByteArray>::make_ret(Ret::Code::InternalError, "failed to write MIDI");
    }

    return RetVal<ByteArray>::make_ok(ByteArray::fromQByteArray(qdata));
}

RetVal<ByteArray> HeadlessConverter::exportSvg(ConverterScore* score, size_t pageIndex, int trimMargin)
{
    // As ConverterController::convertPage with the SVG writer; trimMargin as ConsoleApp does for -T

    if (pageIndex >= pageCount(score)) {
        return RetVal<ByteArray>::make_ret(Ret::Code::UnknownError, "page index out of range");
    }

    auto config = modularity::globalIoc()->resolve<mu::iex::imagesexport::IImagesExportConfiguration>("headlessconverter");
    config->setTrimMarginPixelSize(trimMargin >= 0 ? std::optional<int>(trimMargin) : std::nullopt);
    DEFER {
        config->setTrimMarginPixelSize(std::nullopt);
    };

    ByteArray data;
    io::Buffer buffer(&data);
    buffer.open(io::IODevice::WriteOnly);

    mu::iex::imagesexport::SvgWriter writer(modularity::globalCtx());
    const mu::project::INotationWriter::Options options {
        { mu::project::INotationWriter::OptionKey::PAGE_NUMBER, Val(static_cast<int>(pageIndex)) },
    };

    Ret ret = writer.writeScore(score->project->masterScore(), buffer, options);
    if (!ret) {
        return RetVal<ByteArray>::make_ret(ret);
    }

    return RetVal<ByteArray>::make_ok(data);
}

RetVal<ByteArray> HeadlessConverter::exportPng(ConverterScore* score, size_t pageIndex, float dpi, int trimMargin)
{
    // As ConverterController::convertPage with the PNG writer; dpi and trimMargin as ConsoleApp does
    // for -r and -T

    if (pageIndex >= pageCount(score)) {
        return RetVal<ByteArray>::make_ret(Ret::Code::UnknownError, "page index out of range");
    }

    auto config = modularity::globalIoc()->resolve<mu::iex::imagesexport::IImagesExportConfiguration>("headlessconverter");
    if (dpi > 0) {
        config->setExportPngDpiResolutionOverride(dpi);
    }
    config->setTrimMarginPixelSize(trimMargin >= 0 ? std::optional<int>(trimMargin) : std::nullopt);
    DEFER {
        config->setExportPngDpiResolutionOverride(std::nullopt);
        config->setTrimMarginPixelSize(std::nullopt);
    };

    ByteArray data;
    io::Buffer buffer(&data);
    buffer.open(io::IODevice::WriteOnly);

    mu::iex::imagesexport::PngWriter writer(modularity::globalCtx());
    const mu::project::INotationWriter::Options options {
        { mu::project::INotationWriter::OptionKey::PAGE_NUMBER, Val(static_cast<int>(pageIndex)) },
    };

    Ret ret = writer.writeScore(score->project->masterScore(), buffer, options);
    if (!ret) {
        return RetVal<ByteArray>::make_ret(ret);
    }

    return RetVal<ByteArray>::make_ok(data);
}

RetVal<ByteArray> HeadlessConverter::exportMusicXml(ConverterScore* score)
{
    // As MusicXmlWriter::write

    ByteArray data;
    io::Buffer buffer(&data);
    buffer.open(io::IODevice::WriteOnly);

    if (!mu::iex::musicxml::saveXml(score->project->masterScore(), &buffer)) {
        return RetVal<ByteArray>::make_ret(Ret::Code::InternalError, "failed to write MusicXML");
    }

    return RetVal<ByteArray>::make_ok(data);
}

RetVal<ByteArray> HeadlessConverter::exportPositions(ConverterScore* score, bool segments)
{
    // As the "mpos" and "spos" writers of the notation module

    ByteArray data;
    io::Buffer buffer(&data);
    buffer.open(io::IODevice::WriteOnly);

    using ElementType = mu::notation::PositionsWriter::ElementType;
    mu::notation::PositionsWriter writer(segments ? ElementType::SEGMENT : ElementType::MEASURE, modularity::globalCtx());

    Ret ret = writer.writeScore(score->project->masterScore(), buffer);
    if (!ret) {
        return RetVal<ByteArray>::make_ret(ret);
    }

    return RetVal<ByteArray>::make_ok(data);
}
