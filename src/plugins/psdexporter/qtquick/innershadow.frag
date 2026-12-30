#version 440

// Inner Shadow layer effect (IrSh) as ShaderEffect passes over the layer
// texture. The exporter (QPsdQmlExporterPlugin::applyInnerShadows) makes the
// last pass a layer.effect of the layer and the earlier ones hidden children
// of it, each rendered into a float ShaderEffectSource. The maths is the one
// of QPsdView (src/psdwidget/qpsdabstractitem.cpp: applyEffectsInside):
//   field = 1 - a, a the layer alpha (so 1 everywhere beyond the layer)
//   choked: grown by 'choke' pixels of 3-4 chamfer distance from the pixels
//   the layer covers by at most one half
//   moved by 'offset' whole pixels, away from the light
//   softened by a box as wide as 'blur', applied twice (a tent)
// and the shadow colour is blended into the layer colour with the effect's
// blend mode at field * opacity * layer alpha; the result keeps the layer's
// coverage.
// Pass 0: distance along the row, pass 1: distance along the column and the
// choked field (both only with a choke), pass 2: horizontal tent and offset,
// pass 3: vertical tent and offset, colour and blend (the visible output).
// Every pass knows its value beyond the layer, so no margin is needed.
// All distances are in texels of the layer texture (texW x texH).

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    int isPass;
    float choke;      // pixels the field is grown by
    float blur;       // width of the box
    float texW;       // texel size of 'source' (and of 'image')
    float texH;
    vec2 offset;      // shadow offset, whole texels, y down
    vec4 shadowColor; // straight (not premultiplied) shadow colour
    float shadowOpacity;
    int blendMode;    // the numbering of blend.frag; -1 for Normal
};

layout(binding = 1) uniform sampler2D source; // the layer (premultiplied)
layout(binding = 2) uniform sampler2D image;  // previous pass (r channel)

const int MAX_SIZE = 250; // Photoshop's largest shadow size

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

float overlayChannel(float bg, float fg)
{
    return bg < 0.5 ? 2.0 * bg * fg : 1.0 - 2.0 * (1.0 - bg) * (1.0 - fg);
}

float dodgeChannel(float bg, float fg)
{
    return fg >= 1.0 ? 1.0 : min(1.0, bg / (1.0 - fg));
}

float burnChannel(float bg, float fg)
{
    return fg <= 0.0 ? 0.0 : max(0.0, 1.0 - (1.0 - bg) / fg);
}

float softLightChannel(float bg, float fg)
{
    if (fg <= 0.5)
        return bg - (1.0 - 2.0 * fg) * bg * (1.0 - bg);
    float d = bg <= 0.25 ? ((16.0 * bg - 12.0) * bg + 4.0) * bg : sqrt(bg);
    return bg + (2.0 * fg - 1.0) * (d - bg);
}

float vividChannel(float bg, float fg)
{
    return fg <= 0.5 ? (fg <= 0.0 ? 0.0 : max(0.0, 1.0 - (1.0 - bg) / (2.0 * fg)))
                     : (fg >= 1.0 ? 1.0 : min(1.0, bg / (2.0 * (1.0 - fg))));
}

float pinChannel(float bg, float fg)
{
    return fg <= 0.5 ? min(bg, 2.0 * fg) : max(bg, 2.0 * fg - 1.0);
}

float divideChannel(float bg, float fg)
{
    return fg <= 0.0 ? 1.0 : min(1.0, bg / fg);
}

float lum(vec3 c)
{
    return 0.299 * c.r + 0.587 * c.g + 0.114 * c.b;
}

float sat(vec3 c)
{
    return max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
}

vec3 clipColor(vec3 c)
{
    float l = lum(c);
    float n = min(c.r, min(c.g, c.b));
    float x = max(c.r, max(c.g, c.b));
    if (n < 0.0) c = l + (c - l) * l / (l - n);
    if (x > 1.0) c = l + (c - l) * (1.0 - l) / (x - l);
    return c;
}

vec3 setLum(vec3 c, float l)
{
    return clipColor(c + (l - lum(c)));
}

vec3 setSat(vec3 c, float s)
{
    float cmin = min(c.r, min(c.g, c.b));
    float cmax = max(c.r, max(c.g, c.b));
    return cmax > cmin ? (c - cmin) * s / (cmax - cmin) : vec3(0.0);
}

// B(Cb, Cs) of the W3C compositing model, Cb the layer, Cs the shadow
vec3 blendColor(vec3 Cb, vec3 Cs)
{
    if (blendMode == MULTIPLY)      return Cb * Cs;
    if (blendMode == SCREEN)        return 1.0 - (1.0 - Cb) * (1.0 - Cs);
    if (blendMode == OVERLAY)       return vec3(overlayChannel(Cb.r, Cs.r), overlayChannel(Cb.g, Cs.g), overlayChannel(Cb.b, Cs.b));
    if (blendMode == DARKEN)        return min(Cb, Cs);
    if (blendMode == LIGHTEN)       return max(Cb, Cs);
    if (blendMode == COLOR_DODGE)   return vec3(dodgeChannel(Cb.r, Cs.r), dodgeChannel(Cb.g, Cs.g), dodgeChannel(Cb.b, Cs.b));
    if (blendMode == COLOR_BURN)    return vec3(burnChannel(Cb.r, Cs.r), burnChannel(Cb.g, Cs.g), burnChannel(Cb.b, Cs.b));
    if (blendMode == HARD_LIGHT)    return vec3(overlayChannel(Cs.r, Cb.r), overlayChannel(Cs.g, Cb.g), overlayChannel(Cs.b, Cb.b));
    if (blendMode == SOFT_LIGHT)    return vec3(softLightChannel(Cb.r, Cs.r), softLightChannel(Cb.g, Cs.g), softLightChannel(Cb.b, Cs.b));
    if (blendMode == DIFFERENCE)    return abs(Cb - Cs);
    if (blendMode == EXCLUSION)     return Cb + Cs - 2.0 * Cb * Cs;
    if (blendMode == LINEAR_BURN)   return max(vec3(0.0), Cb + Cs - 1.0);
    if (blendMode == LINEAR_DODGE)  return min(vec3(1.0), Cb + Cs);
    if (blendMode == VIVID_LIGHT)   return vec3(vividChannel(Cb.r, Cs.r), vividChannel(Cb.g, Cs.g), vividChannel(Cb.b, Cs.b));
    if (blendMode == LINEAR_LIGHT)  return clamp(Cb + 2.0 * Cs - 1.0, 0.0, 1.0);
    if (blendMode == PIN_LIGHT)     return vec3(pinChannel(Cb.r, Cs.r), pinChannel(Cb.g, Cs.g), pinChannel(Cb.b, Cs.b));
    if (blendMode == HARD_MIX)      return step(vec3(1.0), Cb + Cs);
    if (blendMode == SUBTRACT)      return max(vec3(0.0), Cb - Cs);
    if (blendMode == DIVIDE)        return vec3(divideChannel(Cb.r, Cs.r), divideChannel(Cb.g, Cs.g), divideChannel(Cb.b, Cs.b));
    if (blendMode == DARKER_COLOR)  return lum(Cb) <= lum(Cs) ? Cb : Cs;
    if (blendMode == LIGHTER_COLOR) return lum(Cb) >= lum(Cs) ? Cb : Cs;
    if (blendMode == HUE)           return setLum(setSat(Cs, sat(Cb)), lum(Cb));
    if (blendMode == SATURATION)    return setLum(setSat(Cb, sat(Cs)), lum(Cb));
    if (blendMode == COLOR)         return setLum(Cs, lum(Cb));
    if (blendMode == LUMINOSITY)    return setLum(Cb, lum(Cs));
    return Cs; // Normal
}

bool beyond(float x, float y)
{
    return x < 0.0 || y < 0.0 || x >= texW || y >= texH;
}

// Layer alpha at a texel; zero beyond the layer
float alphaAt(float x, float y)
{
    if (beyond(x, y))
        return 0.0;
    return texture(source, vec2((x + 0.5) / texW, (y + 0.5) / texH)).a;
}

// Previous pass value at a texel; 'outside' beyond the layer
float passAt(float x, float y, float outside)
{
    if (beyond(x, y))
        return outside;
    return texture(image, vec2((x + 0.5) / texW, (y + 0.5) / texH)).r;
}

// The unmoved, unsoftened shadow at a texel
float fieldAt(float x, float y)
{
    return choke > 0.0 ? passAt(x, y, 1.0) : 1.0 - alphaAt(x, y);
}

// 3-4 chamfer distance of an offset (a, b), in pixels
float chamfer(float a, float b)
{
    return max(a, b) + min(a, b) / 3.0;
}

// Overlap of the boxes |i| <= a and |i| <= b moved apart by m
float overlap(float a, float b, float m)
{
    return max(0.0, min(2.0 * min(a, b) + 1.0, a + b + 1.0 - m));
}

// Weight at distance m of a box of 'blur' pixels applied twice. The box
// covers |i| < r fully and the pixels at r by the fraction f.
float tent(float m, float r, float f)
{
    return (f * f * overlap(r, r, m)
            + 2.0 * f * (1.0 - f) * overlap(r, r - 1.0, m)
            + (1.0 - f) * (1.0 - f) * overlap(r - 1.0, r - 1.0, m)) / (blur * blur);
}

void main()
{
    vec2 texel = floor(qt_TexCoord0 * vec2(texW, texH));

    if (isPass < 2) {
        // Distance to the nearest pixel outside the layer, searched as far
        // as the choke reaches
        float d = min(ceil(choke) + 1.0, float(MAX_SIZE) + 1.0);
        for (int i = 0; i <= MAX_SIZE; ++i) {
            float k = float(i);
            if (k >= d)
                break;
            if (isPass == 0) {
                if (alphaAt(texel.x - k, texel.y) <= 0.5 || alphaAt(texel.x + k, texel.y) <= 0.5)
                    d = k;
            } else {
                d = min(d, chamfer(passAt(texel.x, texel.y - k, 0.0), k));
                d = min(d, chamfer(passAt(texel.x, texel.y + k, 0.0), k));
            }
        }
        float value = d;
        if (isPass == 1)
            value = max(1.0 - alphaAt(texel.x, texel.y), clamp(choke + 0.5 - d, 0.0, 1.0));
        fragColor = vec4(value, 0.0, 0.0, 1.0);
        return;
    }

    // A box up to one pixel wide leaves the field as it is
    float r = blur > 1.0 ? ceil(blur / 2.0 - 0.5) : 0.0;
    float f = blur / 2.0 - r + 0.5;
    vec2 p = texel - offset;
    float field = 0.0;
    for (int i = 0; i <= 2 * MAX_SIZE; ++i) {
        float m = float(i) - 2.0 * r;
        if (m > 2.0 * r)
            break;
        float w = r > 0.0 ? tent(abs(m), r, f) : 1.0;
        field += w * (isPass == 2 ? fieldAt(p.x + m, texel.y) : passAt(texel.x, p.y + m, 1.0));
    }
    if (isPass == 2) {
        fragColor = vec4(field, 0.0, 0.0, 1.0);
        return;
    }

    vec4 layer = texture(source, qt_TexCoord0);
    float ab = layer.a;
    vec3 Cb = ab > 0.0 ? layer.rgb / ab : vec3(0.0);
    vec3 Cs = shadowColor.rgb;
    // The shadow lies on the covered part of a pixel only: the colour
    // changes, the coverage stays
    vec3 co = mix(layer.rgb, ab * blendColor(Cb, Cs), clamp(field, 0.0, 1.0) * shadowOpacity);
    fragColor = vec4(co, ab) * qt_Opacity;
}
