# Copyright (C) 2024 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_layertreecorpus
    SOURCES
        tst_layertreecorpus.cpp
    LIBRARIES
        Qt::PsdCore
        Qt::Test
        Qt::TestPrivate
)

set(_corpus_root "${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty")
target_compile_definitions(tst_layertreecorpus PRIVATE
    CORPUS_ROOT="${_corpus_root}"
)
