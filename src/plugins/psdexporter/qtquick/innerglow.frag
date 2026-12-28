#version 440

// Inner Glow layer effect (IrGl) as two ShaderEffect passes over the layer
// texture. The exporter (QPsdQmlExporterPlugin::applyInnerGlow) makes the
// final pass the first layer.effect of the layer and the first pass a hidden
// child of it, rendered into a float ShaderEffectSource. The intensity
// profiles are the ones of QPsdView (src/psdgui/qpsdeffectraster.cpp:
// innerGlowCenterField and innerGlowField):
//   centre source (glwS SrcC): the layer coverage convolved with a separable
//     triangle kernel of half-width r = round(size), weights (r - |k|) / r^2,
//     zero outside the layer (fitted against the Photoshop composite of
//     psd-zoo effect/inner_glow_center.psd)
//   edge source: 1 - d / size, d the 3-4 chamfer distance (in pixels) from
//     the nearest outside pixel (alpha below one half, or beyond the layer)
// The glow colour is blended into the layer colour with the effect's blend
// mode at intensity * opacity * layer alpha, as QtPsdGui::applyInnerEffects
// does; the result keeps the layer's coverage.
// All distances are in texels of the layer texture (texW x texH).

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    int igPass;       // 0: horizontal pass, 1: vertical pass and composite
    float center;     // 1: centre source, 0: edge source
    float size;       // glow size, in texels
    float choke;      // edge source: choke, 0-1 of the size
    float texW;       // texel size of 'source' (and of 'image')
    float texH;
    vec4 glowColor;   // straight (not premultiplied) glow colour
    float glowOpacity;
    int blendMode;    // the numbering of blend.frag; -1 for Normal
};

layout(binding = 1) uniform sampler2D source; // the layer (premultiplied)
layout(binding = 2) uniform sampler2D image;  // pass 0 result (r channel)

const int MAX_SIZE = 250; // Photoshop's largest glow size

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

// B(Cb, Cs) of the W3C compositing model, Cb the layer, Cs the glow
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

// Layer alpha at a texel; zero beyond the layer
float alphaAt(float x, float y)
{
    if (x < 0.0 || y < 0.0 || x >= texW || y >= texH)
        return 0.0;
    return texture(source, vec2((x + 0.5) / texW, (y + 0.5) / texH)).a;
}

// Pass 0 value at a texel; 'outside' beyond the layer
float passAt(float x, float y, float outside)
{
    if (x < 0.0 || y < 0.0 || x >= texW || y >= texH)
        return outside;
    return texture(image, vec2((x + 0.5) / texW, (y + 0.5) / texH)).r;
}

// 3-4 chamfer distance of an offset (a, b), in pixels
float chamfer(float a, float b)
{
    return max(a, b) + min(a, b) / 3.0;
}

void main()
{
    vec2 texel = floor(qt_TexCoord0 * vec2(texW, texH));
    float r = clamp(floor(size + 0.5), 1.0, float(MAX_SIZE));

    if (igPass == 0) {
        float value = 0.0;
        if (center > 0.5) {
            // Horizontal triangle convolution of the coverage
            for (int i = 1 - MAX_SIZE; i < MAX_SIZE; ++i) {
                float k = float(i);
                if (abs(k) >= r)
                    continue;
                value += alphaAt(texel.x + k, texel.y) * (r - abs(k));
            }
            value /= r * r;
        } else {
            // Distance along the row to the nearest outside texel, searched
            // up to the glow size (beyond it the glow is zero anyway)
            float reach = min(ceil(size) + 1.0, float(MAX_SIZE) + 1.0);
            value = reach;
            for (int i = 0; i <= MAX_SIZE + 1; ++i) {
                float k = float(i);
                if (k >= value)
                    break;
                if (alphaAt(texel.x - k, texel.y) < 0.5 || alphaAt(texel.x + k, texel.y) < 0.5)
                    value = k;
            }
        }
        fragColor = vec4(value, 0.0, 0.0, 1.0);
        return;
    }

    float field = 0.0;
    if (center > 0.5) {
        for (int j = 1 - MAX_SIZE; j < MAX_SIZE; ++j) {
            float k = float(j);
            if (abs(k) >= r)
                continue;
            field += passAt(texel.x, texel.y + k, 0.0) * (r - abs(k));
        }
        field /= r * r;
    } else {
        float reach = min(ceil(size) + 1.0, float(MAX_SIZE) + 1.0);
        float d = reach;
        for (int j = 0; j <= MAX_SIZE + 1; ++j) {
            float k = float(j);
            if (k >= d)
                break;
            d = min(d, chamfer(passAt(texel.x, texel.y - k, 0.0), k));
            d = min(d, chamfer(passAt(texel.x, texel.y + k, 0.0), k));
        }
        float s = max(1.0, size);
        // Choke widens the full-strength band at the edge; the glow then
        // fades over the rest of the size (choke 0: 1 - d / size)
        float fade = max(1.0, s * (1.0 - choke));
        field = (s - d) / fade;
    }

    vec4 layer = texture(source, qt_TexCoord0);
    float ab = layer.a;
    float ga = clamp(field, 0.0, 1.0) * glowOpacity * ab;
    vec3 Cb = ab > 0.0 ? layer.rgb / ab : vec3(0.0);
    vec3 Cs = glowColor.rgb;
    // W3C source-over with blend mode, the glow over the layer
    float ao = ga + ab * (1.0 - ga);
    vec3 co = ga * (1.0 - ab) * Cs + ga * ab * blendColor(Cb, Cs) + (1.0 - ga) * layer.rgb;
    fragColor = vec4(co, ao) * qt_Opacity;
}
