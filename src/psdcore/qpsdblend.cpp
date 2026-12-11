// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdblend.h"

QT_BEGIN_NAMESPACE

namespace QPsdBlend {
Mode from(const QByteArray &key) {
    static const QHash<QByteArray, Mode> converter =
        {
         { "pass", PassThrough },
         { "norm", Normal },
         { "diss", Dissolve },
         { "dark", Darken },
         { "mul ", Multiply },
         { "idiv", ColorBurn },
         { "lbrn", LinearBurn },
         { "dkCl", DarkerColor },
         { "lite", Lighten },
         { "scrn", Screen },
         { "div ", ColorDodge },
         { "lddg", LinearDodge },
         { "lgCl", LighterColor },
         { "over", Overlay },
         { "sLit", SoftLight },
         { "hLit", HardLight },
         { "vLit", VividLight },
         { "lLit", LinearLight },
         { "pLit", PinLight },
         { "hMix", HardMix },
         { "diff", Difference },
         { "smud", Exclusion },
         { "fsub", Subtract },
         { "fdiv", Divide },
         { "hue ", Hue },
         { "sat ", Saturation },
         { "colr", Color },
         { "lum ", Luminosity },
         // Descriptor (lfx2/descriptor "BlnM" enum) spellings
         { "Nrml", Normal },
         { "Dslv", Dissolve },
         { "Drkn", Darken },
         { "Mltp", Multiply },
         { "CBrn", ColorBurn },
         { "linearBurn", LinearBurn },
         { "darkerColor", DarkerColor },
         { "Lghn", Lighten },
         { "Scrn", Screen },
         { "CDdg", ColorDodge },
         { "linearDodge", LinearDodge },
         { "lighterColor", LighterColor },
         { "Ovrl", Overlay },
         { "SftL", SoftLight },
         { "HrdL", HardLight },
         { "vividLight", VividLight },
         { "linearLight", LinearLight },
         { "pinLight", PinLight },
         { "hardMix", HardMix },
         { "Dfrn", Difference },
         { "Xclu", Exclusion },
         { "blendSubtraction", Subtract },
         { "blendDivide", Divide },
         { "H   ", Hue },
         { "Strt", Saturation },
         { "Clr ", Color },
         { "Lmns", Luminosity },
         { "passThrough", PassThrough },
         // String IDs of the same enum: newer Photoshop versions write these
         // (e.g. "multiply") instead of the four-character codes above, named
         // as in Adobe's scripting BlendMode constants. The rest of the
         // string IDs (linearBurn, darkerColor, ...) are listed above.
         { "normal", Normal },
         { "dissolve", Dissolve },
         { "darken", Darken },
         { "multiply", Multiply },
         { "colorBurn", ColorBurn },
         { "lighten", Lighten },
         { "screen", Screen },
         { "colorDodge", ColorDodge },
         { "overlay", Overlay },
         { "softLight", SoftLight },
         { "hardLight", HardLight },
         { "difference", Difference },
         { "exclusion", Exclusion },
         { "hue", Hue },
         { "saturation", Saturation },
         { "color", Color },
         { "luminosity", Luminosity },
         };
    return converter.value(key, Invalid);
}

QByteArray toKey(Mode mode) {
    static const QHash<Mode, QByteArray> converter =
        {
         { PassThrough, "pass" },
         { Normal, "norm" },
         { Dissolve, "diss" },
         { Darken, "dark" },
         { Multiply, "mul " },
         { ColorBurn, "idiv" },
         { LinearBurn, "lbrn" },
         { DarkerColor, "dkCl" },
         { Lighten, "lite" },
         { Screen, "scrn" },
         { ColorDodge, "div " },
         { LinearDodge, "lddg" },
         { LighterColor, "lgCl" },
         { Overlay, "over" },
         { SoftLight, "sLit" },
         { HardLight, "hLit" },
         { VividLight, "vLit" },
         { LinearLight, "lLit" },
         { PinLight, "pLit" },
         { HardMix, "hMix" },
         { Difference, "diff" },
         { Exclusion, "smud" },
         { Subtract, "fsub" },
         { Divide, "fdiv" },
         { Hue, "hue " },
         { Saturation, "sat " },
         { Color, "colr" },
         { Luminosity, "lum " },
         };
    return converter.value(mode, "norm");
}
}

QT_END_NAMESPACE
