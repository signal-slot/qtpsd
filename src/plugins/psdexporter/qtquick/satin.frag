#version 440

// Satin layer effect (satn) as a chain of four ShaderEffect passes. The
// exporter (QPsdQmlExporterPlugin::satinEffect) puts the passes into the
// layer.effect of the layer item, so 'source' is the layer's own pixels.
// The maths is the one of QPsdView (src/psdgui/qpsdeffectraster.cpp:
// satinField, applyInnerEffects):
//   field = |a(p + d) - a(p - d)|, a the layer alpha, d the light offset
//   blurred by two separable box blurs of radius round(size / 2), whose
//   window counts only the samples inside the layer
//   optionally inverted, then a colour of alpha field * opacity * a
//   blended over the layer with the effect's blend mode (W3C compositing).
// Pass 0: field + horizontal box, pass 1: vertical box, pass 2: horizontal
// box, pass 3: vertical box + colour + blend (the visible output).
// Offsets and steps are in texture coordinates.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    int satinPass;
    int blendMode;      // the numbering of blend.frag, -1 = normal
    int radius;         // box radius, in layer pixels
    float invert;       // 1: invert the field
    float satinOpacity;
    vec2 offset;        // +d, in texture coordinates
    vec2 dir;           // one layer pixel along the pass direction
    vec4 satinColor;    // straight (non-premultiplied) colour
};

layout(binding = 1) uniform sampler2D source;  // the layer (premultiplied)
layout(binding = 2) uniform sampler2D field;   // the previous pass

// Blend mode constants (match values used in exporter's applyBlendModes)
const int MULTIPLY = 0;
const int SCREEN = 1;
const int OVERLAY = 2;
const int DARKEN = 3;
const int LIGHTEN = 4;
const int COLOR_DODGE = 5;
const int COLOR_BURN = 6;
const int HARD_LIGHT = 7;
const int SOFT_LIGHT = 8;
const int DIFFERENCE = 9;
const int EXCLUSION = 10;
const int LINEAR_BURN = 11;
const int LINEAR_DODGE = 12;
const int VIVID_LIGHT = 13;
const int LINEAR_LIGHT = 14;
const int PIN_LIGHT = 15;
const int HARD_MIX = 16;
const int SUBTRACT = 17;
const int DIVIDE = 18;
const int DARKER_COLOR = 19;
const int LIGHTER_COLOR = 20;
const int HUE = 21;
const int SATURATION = 22;
const int COLOR = 23;
const int LUMINOSITY = 24;

// --- Separable blend modes ---

vec3 blendMultiply(vec3 bg, vec3 fg) {
    return bg * fg;
}

vec3 blendScreen(vec3 bg, vec3 fg) {
    return 1.0 - (1.0 - bg) * (1.0 - fg);
}

vec3 blendOverlay(vec3 bg, vec3 fg) {
    return vec3(
        bg.r < 0.5 ? 2.0 * bg.r * fg.r : 1.0 - 2.0 * (1.0 - bg.r) * (1.0 - fg.r),
        bg.g < 0.5 ? 2.0 * bg.g * fg.g : 1.0 - 2.0 * (1.0 - bg.g) * (1.0 - fg.g),
        bg.b < 0.5 ? 2.0 * bg.b * fg.b : 1.0 - 2.0 * (1.0 - bg.b) * (1.0 - fg.b)
    );
}

vec3 blendDarken(vec3 bg, vec3 fg) {
    return min(bg, fg);
}

vec3 blendLighten(vec3 bg, vec3 fg) {
    return max(bg, fg);
}

vec3 blendColorDodge(vec3 bg, vec3 fg) {
    return vec3(
        fg.r >= 1.0 ? 1.0 : min(1.0, bg.r / (1.0 - fg.r)),
        fg.g >= 1.0 ? 1.0 : min(1.0, bg.g / (1.0 - fg.g)),
        fg.b >= 1.0 ? 1.0 : min(1.0, bg.b / (1.0 - fg.b))
    );
}

vec3 blendColorBurn(vec3 bg, vec3 fg) {
    return vec3(
        fg.r <= 0.0 ? 0.0 : max(0.0, 1.0 - (1.0 - bg.r) / fg.r),
        fg.g <= 0.0 ? 0.0 : max(0.0, 1.0 - (1.0 - bg.g) / fg.g),
        fg.b <= 0.0 ? 0.0 : max(0.0, 1.0 - (1.0 - bg.b) / fg.b)
    );
}

vec3 blendHardLight(vec3 bg, vec3 fg) {
    return vec3(
        fg.r < 0.5 ? 2.0 * bg.r * fg.r : 1.0 - 2.0 * (1.0 - bg.r) * (1.0 - fg.r),
        fg.g < 0.5 ? 2.0 * bg.g * fg.g : 1.0 - 2.0 * (1.0 - bg.g) * (1.0 - fg.g),
        fg.b < 0.5 ? 2.0 * bg.b * fg.b : 1.0 - 2.0 * (1.0 - bg.b) * (1.0 - fg.b)
    );
}

float softLightChannel(float bg, float fg) {
    if (fg <= 0.5) {
        return bg - (1.0 - 2.0 * fg) * bg * (1.0 - bg);
    } else {
        float d = (bg <= 0.25)
            ? ((16.0 * bg - 12.0) * bg + 4.0) * bg
            : sqrt(bg);
        return bg + (2.0 * fg - 1.0) * (d - bg);
    }
}

vec3 blendSoftLight(vec3 bg, vec3 fg) {
    return vec3(
        softLightChannel(bg.r, fg.r),
        softLightChannel(bg.g, fg.g),
        softLightChannel(bg.b, fg.b)
    );
}

vec3 blendDifference(vec3 bg, vec3 fg) {
    return abs(bg - fg);
}

vec3 blendExclusion(vec3 bg, vec3 fg) {
    return bg + fg - 2.0 * bg * fg;
}

vec3 blendLinearBurn(vec3 bg, vec3 fg) {
    return max(vec3(0.0), bg + fg - 1.0);
}

vec3 blendLinearDodge(vec3 bg, vec3 fg) {
    return min(vec3(1.0), bg + fg);
}

vec3 blendVividLight(vec3 bg, vec3 fg) {
    return vec3(
        fg.r <= 0.5 ? (fg.r <= 0.0 ? 0.0 : max(0.0, 1.0 - (1.0 - bg.r) / (2.0 * fg.r)))
                     : (fg.r >= 1.0 ? 1.0 : min(1.0, bg.r / (2.0 * (1.0 - fg.r)))),
        fg.g <= 0.5 ? (fg.g <= 0.0 ? 0.0 : max(0.0, 1.0 - (1.0 - bg.g) / (2.0 * fg.g)))
                     : (fg.g >= 1.0 ? 1.0 : min(1.0, bg.g / (2.0 * (1.0 - fg.g)))),
        fg.b <= 0.5 ? (fg.b <= 0.0 ? 0.0 : max(0.0, 1.0 - (1.0 - bg.b) / (2.0 * fg.b)))
                     : (fg.b >= 1.0 ? 1.0 : min(1.0, bg.b / (2.0 * (1.0 - fg.b))))
    );
}

vec3 blendLinearLight(vec3 bg, vec3 fg) {
    return clamp(bg + 2.0 * fg - 1.0, 0.0, 1.0);
}

vec3 blendPinLight(vec3 bg, vec3 fg) {
    return vec3(
        fg.r <= 0.5 ? min(bg.r, 2.0 * fg.r) : max(bg.r, 2.0 * fg.r - 1.0),
        fg.g <= 0.5 ? min(bg.g, 2.0 * fg.g) : max(bg.g, 2.0 * fg.g - 1.0),
        fg.b <= 0.5 ? min(bg.b, 2.0 * fg.b) : max(bg.b, 2.0 * fg.b - 1.0)
    );
}

vec3 blendHardMix(vec3 bg, vec3 fg) {
    return vec3(
        bg.r + fg.r >= 1.0 ? 1.0 : 0.0,
        bg.g + fg.g >= 1.0 ? 1.0 : 0.0,
        bg.b + fg.b >= 1.0 ? 1.0 : 0.0
    );
}

vec3 blendSubtract(vec3 bg, vec3 fg) {
    return max(vec3(0.0), bg - fg);
}

vec3 blendDivide(vec3 bg, vec3 fg) {
    return vec3(
        fg.r <= 0.0 ? 1.0 : min(1.0, bg.r / fg.r),
        fg.g <= 0.0 ? 1.0 : min(1.0, bg.g / fg.g),
        fg.b <= 0.0 ? 1.0 : min(1.0, bg.b / fg.b)
    );
}

// --- Non-separable blend modes (HSL) ---

float lum(vec3 c) {
    return 0.299 * c.r + 0.587 * c.g + 0.114 * c.b;
}

float sat(vec3 c) {
    return max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
}

vec3 clipColor(vec3 c) {
    float l = lum(c);
    float n = min(c.r, min(c.g, c.b));
    float x = max(c.r, max(c.g, c.b));
    if (n < 0.0) c = l + (c - l) * l / (l - n);
    if (x > 1.0) c = l + (c - l) * (1.0 - l) / (x - l);
    return c;
}

vec3 setLum(vec3 c, float l) {
    return clipColor(c + (l - lum(c)));
}

vec3 setSat(vec3 c, float s) {
    float cmin = min(c.r, min(c.g, c.b));
    float cmax = max(c.r, max(c.g, c.b));
    if (cmax > cmin) {
        return (c - cmin) * s / (cmax - cmin);
    }
    return vec3(0.0);
}

bool inside(vec2 p) {
    return p.x >= 0.0 && p.y >= 0.0 && p.x < 1.0 && p.y < 1.0;
}

float alphaAt(vec2 p) {
    return inside(p) ? texture(source, p).a : 0.0;
}

float satinDiff(vec2 p) {
    return abs(alphaAt(p + offset) - alphaAt(p - offset));
}

// Photoshop's satin size is at most 250 px: radius round(size / 2) <= 125.
// The loop has a constant bound (GLSL ES 100) and stops after 2 * radius + 1.
const int MAX_RADIUS = 125;

// Box mean along 'dir' of the field (pass 0: computed from the alpha, other
// passes: read from the previous one), over the samples inside the layer
float boxMean(vec2 p) {
    float sum = 0.0;
    float n = 0.0;
    int r = min(radius, MAX_RADIUS);
    for (int i = 0; i <= 2 * MAX_RADIUS; ++i) {
        if (i > 2 * r)
            break;
        vec2 q = p + float(i - r) * dir;
        if (!inside(q))
            continue;
        sum += satinPass == 0 ? satinDiff(q) : texture(field, q).r;
        n += 1.0;
    }
    return n > 0.0 ? sum / n : 0.0;
}

vec3 blendColor(vec3 Cb, vec3 Cs) {
    if (blendMode == MULTIPLY)              return blendMultiply(Cb, Cs);
    else if (blendMode == SCREEN)           return blendScreen(Cb, Cs);
    else if (blendMode == OVERLAY)          return blendOverlay(Cb, Cs);
    else if (blendMode == DARKEN)           return blendDarken(Cb, Cs);
    else if (blendMode == LIGHTEN)          return blendLighten(Cb, Cs);
    else if (blendMode == COLOR_DODGE)      return blendColorDodge(Cb, Cs);
    else if (blendMode == COLOR_BURN)       return blendColorBurn(Cb, Cs);
    else if (blendMode == HARD_LIGHT)       return blendHardLight(Cb, Cs);
    else if (blendMode == SOFT_LIGHT)       return blendSoftLight(Cb, Cs);
    else if (blendMode == DIFFERENCE)       return blendDifference(Cb, Cs);
    else if (blendMode == EXCLUSION)        return blendExclusion(Cb, Cs);
    else if (blendMode == LINEAR_BURN)      return blendLinearBurn(Cb, Cs);
    else if (blendMode == LINEAR_DODGE)     return blendLinearDodge(Cb, Cs);
    else if (blendMode == VIVID_LIGHT)      return blendVividLight(Cb, Cs);
    else if (blendMode == LINEAR_LIGHT)     return blendLinearLight(Cb, Cs);
    else if (blendMode == PIN_LIGHT)        return blendPinLight(Cb, Cs);
    else if (blendMode == HARD_MIX)         return blendHardMix(Cb, Cs);
    else if (blendMode == SUBTRACT)         return blendSubtract(Cb, Cs);
    else if (blendMode == DIVIDE)           return blendDivide(Cb, Cs);
    else if (blendMode == DARKER_COLOR)     return lum(Cb) <= lum(Cs) ? Cb : Cs;
    else if (blendMode == LIGHTER_COLOR)    return lum(Cb) >= lum(Cs) ? Cb : Cs;
    else if (blendMode == HUE)              return setLum(setSat(Cs, sat(Cb)), lum(Cb));
    else if (blendMode == SATURATION)       return setLum(setSat(Cb, sat(Cs)), lum(Cb));
    else if (blendMode == COLOR)            return setLum(Cs, lum(Cb));
    else if (blendMode == LUMINOSITY)       return setLum(Cb, lum(Cs));
    return Cs; // normal
}

void main() {
    vec2 p = qt_TexCoord0;
    if (satinPass < 3) {
        fragColor = vec4(vec3(boxMean(p)), 1.0);
        return;
    }
    float f = clamp(boxMean(p), 0.0, 1.0);
    if (invert > 0.5)
        f = 1.0 - f;
    vec4 layer = texture(source, p);
    float da = layer.a;
    // The effect colour, clipped to the layer's coverage
    float fa = f * satinOpacity * da;
    vec3 Cs = satinColor.rgb;
    vec3 Cb = da > 0.0 ? layer.rgb / da : vec3(0.0);
    vec3 B = blendColor(Cb, Cs);
    float Ao = fa + da * (1.0 - fa);
    vec3 Co = (1.0 - da) * Cs * fa + (1.0 - fa) * layer.rgb + fa * da * B;
    fragColor = vec4(Co, Ao) * qt_Opacity;
}
