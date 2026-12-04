# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: BSD-3-Clause

# Local, headless measurement tool. It is a plain executable on purpose and is
# never registered with ctest.
qt_internal_add_executable(psdview_similarity
    NO_INSTALL
    SOURCES
        main.cpp
        compare.h
    LIBRARIES
        Qt::Core
        Qt::Gui
        Qt::Widgets
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdWidget
)
