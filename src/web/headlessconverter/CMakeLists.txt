# SPDX-License-Identifier: GPL-3.0-only
# MuseScore-Studio-CLA-applies
#
# MuseScore Studio
# Music Composition & Notation
#
# Copyright (C) 2026 MuseScore Limited and others
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License version 3 as
# published by the Free Software Foundation.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

# Headless score converter, exposed as a small C API (see headlessconverterapi.cpp).
# Built by the "headless-converter" build configuration.

if (NOT CC_IS_EMCC)
    message(FATAL_ERROR "The headless-converter configuration requires Emscripten")
endif()

find_package(Qt6 REQUIRED COMPONENTS CorePrivate GuiPrivate)

add_executable(headlessconverter
    headlessplatform.cpp
    headlessplatform.h
    headlessconverter.cpp
    headlessconverter.h
    headlessconverterapi.cpp

    # The notation module's .mpos/.spos writer; the converter has no notation module
    ${PROJECT_SOURCE_DIR}/src/notation/internal/positionswriter.cpp
)

set_target_properties(headlessconverter PROPERTIES OUTPUT_NAME headless-converter SUFFIX ".mjs")

# headlessplatform.cpp is a statically linked Qt plugin
target_compile_definitions(headlessconverter PRIVATE QT_STATICPLUGIN)

target_include_directories(headlessconverter PRIVATE
    ${PROJECT_BINARY_DIR}
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/src
    ${MUSE_FRAMEWORK_PATH}/src/framework
    ${MUSE_FRAMEWORK_PATH}/src/framework/global
)

target_link_libraries(headlessconverter PRIVATE
    Qt::Core
    Qt::Gui
    Qt::GuiPrivate
    muse::global
    muse::draw
    engraving
    iex_musicxml
    iex_midi
    iex_imagesexport
)

# The Qt wasm platform plugin needs a browser DOM; we use our own headless
# platform (headlessplatform.cpp) so that the converter also runs in workers and Node.js.
qt_import_plugins(headlessconverter EXCLUDE_BY_TYPE platforms)

set(HEADLESSCONVERTER_EXPORTED_FUNCTIONS
    _malloc
    _free
    _mshc_init
    _mshc_load
    _mshc_destroy
    _mshc_page_count
    _mshc_save_mscz
    _mshc_save_midi
    _mshc_save_svg
    _mshc_save_png
    _mshc_save_musicxml
    _mshc_save_positions
    _mshc_result_free
)
list(JOIN HEADLESSCONVERTER_EXPORTED_FUNCTIONS "," HEADLESSCONVERTER_EXPORTED_FUNCTIONS)

target_link_options(headlessconverter PRIVATE
    ${EMCC_LINKER_FLAGS}
    -lembind
    "SHELL:-s MODULARIZE=1"
    "SHELL:-s EXPORT_ES6=1"
    "SHELL:-s EXPORT_NAME=createHeadlessConverter"
    "SHELL:-s ENVIRONMENT=web,worker,node"
    "SHELL:-s INVOKE_RUN=0"
    "SHELL:-s EXIT_RUNTIME=0"
    "SHELL:-s ALLOW_MEMORY_GROWTH=1"
    "SHELL:-s EXPORTED_FUNCTIONS=[${HEADLESSCONVERTER_EXPORTED_FUNCTIONS}]"
    "SHELL:-s EXPORTED_RUNTIME_METHODS=[HEAPU8,HEAPU32,stringToNewUTF8]"
)

# The npm package: the worker entry point and package files, next to the wasm module
add_custom_command(TARGET headlessconverter POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_CURRENT_LIST_DIR}/js/worker.mjs
        ${CMAKE_CURRENT_LIST_DIR}/js/package.json
        ${CMAKE_CURRENT_LIST_DIR}/js/README.md
        ${PROJECT_SOURCE_DIR}/LICENSE.txt
        $<TARGET_FILE_DIR:headlessconverter>
)

# The license files of the fonts that engraving embeds, in font-licenses/<font directory>/
file(GLOB font_license_files RELATIVE ${PROJECT_SOURCE_DIR}/fonts
    ${PROJECT_SOURCE_DIR}/fonts/*/OFL.txt
    ${PROJECT_SOURCE_DIR}/fonts/*/LICENSE
    ${PROJECT_SOURCE_DIR}/fonts/*/LICENSE.txt
    ${PROJECT_SOURCE_DIR}/fonts/gootville/readme.txt
)
foreach(f ${font_license_files})
    get_filename_component(font_dir ${f} DIRECTORY)
    add_custom_command(TARGET headlessconverter POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:headlessconverter>/font-licenses/${font_dir}
        COMMAND ${CMAKE_COMMAND} -E copy ${PROJECT_SOURCE_DIR}/fonts/${f} $<TARGET_FILE_DIR:headlessconverter>/font-licenses/${font_dir}
    )
endforeach()
