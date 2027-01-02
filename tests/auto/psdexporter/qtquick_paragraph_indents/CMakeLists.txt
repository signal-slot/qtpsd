# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Paragraph indents and spacing, which the QtQuick export does not draw, are
# reported as unsupported.
qt_internal_add_test(tst_psdexporter_qtquick_paragraph_indents
    SOURCES
        tst_psdexporter_qtquick_paragraph_indents.cpp
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)

# The PSDs are read from the psd-zoo submodule.
target_compile_definitions(tst_psdexporter_qtquick_paragraph_indents PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)
