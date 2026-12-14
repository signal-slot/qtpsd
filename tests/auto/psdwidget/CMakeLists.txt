# Copyright (C) 2024 Signal Slot Inc.
# SPDX-License-Identifier: BSD-3-Clause

if(NOT QT_BUILD_STANDALONE_TESTS AND NOT QT_BUILDING_QT)
    cmake_minimum_required(VERSION 3.16)
    project(tst_psdwidget LANGUAGES CXX)
    find_package(Qt6BuildInternals REQUIRED COMPONENTS STANDALONE_TEST)
endif()

qt_internal_add_test(tst_qpsdview
    SOURCES
        qpsdview/tst_qpsdview.cpp
    LIBRARIES
        Qt::Test
        Qt::Gui
        Qt::Widgets
        Qt::PsdCore
        Qt::PsdWidget
)

# User (raster) layer masks, including the real user mask
add_subdirectory(usermask)

# Vector mask feather against the Photoshop composite
add_subdirectory(vectormaskfeather)

add_subdirectory(artboardoffsets)
add_subdirectory(artboardrender)

# Transparency Shapes Layer (tsly) against the Photoshop Image Data
add_subdirectory(transparencyshapes)

qt_internal_add_test(tst_qpsdshape_inject
    SOURCES
        qpsdshapeinject/tst_qpsdshapeinject.cpp
    LIBRARIES
        Qt::Test
        Qt::Gui
        Qt::Widgets
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdWidget
)

add_subdirectory(blending)
add_subdirectory(folderrender)
add_subdirectory(groupeffects)
add_subdirectory(gradientlayer)
add_subdirectory(fillopacity)
add_subdirectory(blur)
add_subdirectory(adjustments)
# Grain adjustment layers drawn from the Photoshop composite
add_subdirectory(grainrender)
add_subdirectory(glowshadow)
add_subdirectory(layereffects)
add_subdirectory(ellipsepath)
add_subdirectory(textlayout)
add_subdirectory(psdtoolsrobustness)
add_subdirectory(gradientoverlayblend)
add_subdirectory(agpsdrobustness)
add_subdirectory(shapegradient)
add_subdirectory(placedrender)
add_subdirectory(newzoofloor)
add_subdirectory(effectguard)
# Layer effects other than the drop shadow drawn on text (not Photoshop-measured)
add_subdirectory(texteffectguard)
# Layer opacity faded to Photoshop's rounded levels
add_subdirectory(opacityfade)
add_subdirectory(strokes)
add_subdirectory(shapeemptyrect)
add_subdirectory(textparagraph)
add_subdirectory(adjustmentreadback)

# Camera Raw filter Clarity and Dehaze against the Photoshop composite
add_subdirectory(clarity)

# QPsdView regression guards against the Photoshop composite
add_subdirectory(textguard)
add_subdirectory(fillshapeguard)
add_subdirectory(groupmaskguard)
add_subdirectory(adjustblendguard)
add_subdirectory(canvasguard)
add_subdirectory(miscguard)
add_subdirectory(shapelayerguard)

# Faux bold (synthetic emboldening) against the Photoshop Image Data
add_subdirectory(fauxbold)
add_subdirectory(gradientstroke)

# Tracking and horizontal scale against the Photoshop Image Data
add_subdirectory(texttracking)

# Vertical text (top-to-bottom runs) against the Photoshop Image Data
add_subdirectory(verticaltext)

# Baseline shift of point text against the Photoshop Image Data
add_subdirectory(textbaseline)

# Justified paragraph text against the Photoshop Image Data
add_subdirectory(textjustifyguard)
