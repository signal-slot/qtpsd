#version 440

// Bevel and Emboss layer effect (ebbl), technique Smooth, as two ShaderEffect
// passes over the layer texture. The exporter
// (QPsdQmlExporterPlugin::applyBevel) makes the last pass a layer.effect of
// the layer and the first one a hidden child of it, rendered into a float
// ShaderEffectSource. The maths was fitted to the Photoshop composites of
// psd-zoo bevel/*.psd (see tests/auto/psdexporter/qtquick_bevel):
//   B = the layer alpha softened by a box of 'radius' pixels applied twice
//       (a tent K(j) = (radius - |j|) / radius^2), along x and along y
//   g = slope * grad B, by central differences (slope = radius * depth,
//       negative for the direction Down)
//   shade = (-g . light.xy + light.z) / sqrt(|g|^2 + 1), the Lambert term
//       of the surface normal (-g, 1) and the light
//   highlight = (shade - light.z) / (1 - light.z), shadow = (light.z -
//       shade) / light.z, both clamped to 0..1
// and the highlight and shadow colours are blended into the layer colour
// with their blend modes at highlight / shadow * opacity, on the covered
// part of a pixel only: the bevel lies inside the layer, the coverage stays.
// Pass 0: the tent and its derivative along the row (r and g), pass 1: both
// along the column, the shading and the blend (the visible output).
// The alpha is zero beyond the layer, so no margin is needed.
// All distances are in texels of the layer texture (texW x texH).

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    int bevelPass;
    float radius;         // half-width of the tent
    float slope;          // radius * depth, negative for the direction Down
    float texW;           // texel size of 'source' (and of 'image')
    float texH;
    vec3 light;           // unit vector to the light: x right, y down, z up
    vec4 highlightColor;  // straight (not premultiplied) colours
    vec4 shadowColor;
    float highlightOpacity;
    float shadowOpacity;
    int highlightMode;    // the numbering of blend.frag; -1 for Normal
    int shadowMode;
};

layout(binding = 1) uniform sampler2D source; // the layer (premultiplied)
layout(binding = 2) uniform sampler2D image;  // pass 0 (r: tent, g: derivative)

const int MAX_RADIUS = 250; // Photoshop's largest bevel size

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

// B(Cb, Cs) of the W3C compositing model, Cb the layer, Cs the effect colour
vec3 blendColor(int mode, vec3 Cb, vec3 Cs)
{
    if (mode == MULTIPLY)      return Cb * Cs;
    if (mode == SCREEN)        return 1.0 - (1.0 - Cb) * (1.0 - Cs);
    if (mode == OVERLAY)       return vec3(overlayChannel(Cb.r, Cs.r), overlayChannel(Cb.g, Cs.g), overlayChannel(Cb.b, Cs.b));
    if (mode == DARKEN)        return min(Cb, Cs);
    if (mode == LIGHTEN)       return max(Cb, Cs);
    if (mode == COLOR_DODGE)   return vec3(dodgeChannel(Cb.r, Cs.r), dodgeChannel(Cb.g, Cs.g), dodgeChannel(Cb.b, Cs.b));
    if (mode == COLOR_BURN)    return vec3(burnChannel(Cb.r, Cs.r), burnChannel(Cb.g, Cs.g), burnChannel(Cb.b, Cs.b));
    if (mode == HARD_LIGHT)    return vec3(overlayChannel(Cs.r, Cb.r), overlayChannel(Cs.g, Cb.g), overlayChannel(Cs.b, Cb.b));
    if (mode == SOFT_LIGHT)    return vec3(softLightChannel(Cb.r, Cs.r), softLightChannel(Cb.g, Cs.g), softLightChannel(Cb.b, Cs.b));
    if (mode == DIFFERENCE)    return abs(Cb - Cs);
    if (mode == EXCLUSION)     return Cb + Cs - 2.0 * Cb * Cs;
    if (mode == LINEAR_BURN)   return max(vec3(0.0), Cb + Cs - 1.0);
    if (mode == LINEAR_DODGE)  return min(vec3(1.0), Cb + Cs);
    if (mode == VIVID_LIGHT)   return vec3(vividChannel(Cb.r, Cs.r), vividChannel(Cb.g, Cs.g), vividChannel(Cb.b, Cs.b));
    if (mode == LINEAR_LIGHT)  return clamp(Cb + 2.0 * Cs - 1.0, 0.0, 1.0);
    if (mode == PIN_LIGHT)     return vec3(pinChannel(Cb.r, Cs.r), pinChannel(Cb.g, Cs.g), pinChannel(Cb.b, Cs.b));
    if (mode == HARD_MIX)      return step(vec3(1.0), Cb + Cs);
    if (mode == SUBTRACT)      return max(vec3(0.0), Cb - Cs);
    if (mode == DIVIDE)        return vec3(divideChannel(Cb.r, Cs.r), divideChannel(Cb.g, Cs.g), divideChannel(Cb.b, Cs.b));
    if (mode == DARKER_COLOR)  return lum(Cb) <= lum(Cs) ? Cb : Cs;
    if (mode == LIGHTER_COLOR) return lum(Cb) >= lum(Cs) ? Cb : Cs;
    if (mode == HUE)           return setLum(setSat(Cs, sat(Cb)), lum(Cb));
    if (mode == SATURATION)    return setLum(setSat(Cb, sat(Cs)), lum(Cb));
    if (mode == COLOR)         return setLum(Cs, lum(Cb));
    if (mode == LUMINOSITY)    return setLum(Cb, lum(Cs));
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

// Pass 0 at a texel (r: tent, g: derivative); zero beyond the layer
vec2 passAt(float x, float y)
{
    if (beyond(x, y))
        return vec2(0.0);
    return texture(image, vec2((x + 0.5) / texW, (y + 0.5) / texH)).rg;
}

// The tent at the offset j, not normalized
float tent(float j, float r)
{
    return max(0.0, r - abs(j));
}

void main()
{
    vec2 texel = floor(qt_TexCoord0 * vec2(texW, texH));
    float r = clamp(radius, 1.0, float(MAX_RADIUS));
    // The largest offset the tent covers, and the sum of its weights
    float n = ceil(r) - 1.0;
    float norm = r * (2.0 * n + 1.0) - n * (n + 1.0);

    // .x: the tent of the first channel, .y: the central difference of the
    // tent ((B(x + 1) - B(x - 1)) / 2) of the second one
    vec2 sum = vec2(0.0);
    for (int i = 0; i <= 2 * MAX_RADIUS + 2; ++i) {
        float j = float(i) - n - 1.0;
        if (j > n + 1.0)
            break;
        float k = tent(j, r);
        float d = (tent(j - 1.0, r) - tent(j + 1.0, r)) / 2.0;
        if (bevelPass == 0) {
            float a = alphaAt(texel.x + j, texel.y);
            sum += vec2(k, d) * a;
        } else {
            vec2 p = passAt(texel.x, texel.y + j);
            sum += vec2(k * p.g, d * p.r);
        }
    }
    sum /= norm;
    if (bevelPass == 0) {
        fragColor = vec4(sum, 0.0, 1.0);
        return;
    }

    // sum: the gradient of the softened alpha
    vec2 g = slope * sum;
    float shade = (-dot(g, light.xy) + light.z) / sqrt(dot(g, g) + 1.0);
    float highlight = clamp((shade - light.z) / max(1.0 - light.z, 1e-6), 0.0, 1.0);
    float shadow = clamp((light.z - shade) / max(light.z, 1e-6), 0.0, 1.0);

    vec4 layer = texture(source, qt_TexCoord0);
    float ab = layer.a;
    vec3 c = ab > 0.0 ? layer.rgb / ab : vec3(0.0);
    c = mix(c, blendColor(shadowMode, c, shadowColor.rgb), shadow * shadowOpacity);
    c = mix(c, blendColor(highlightMode, c, highlightColor.rgb), highlight * highlightOpacity);
    fragColor = vec4(c * ab, ab) * qt_Opacity;
}
