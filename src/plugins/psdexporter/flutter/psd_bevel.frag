#version 460 core

// Photoshop Bevel and Emboss layer effect (ebbl), technique Smooth, for
// Flutter (FragmentProgram), run by PsdBevel (psd_bevel.dart). Port of the
// QtQuick exporter's bevel.frag, whose maths was fitted to the Photoshop
// composites of psd-zoo bevel/*.psd:
//   B = the layer alpha softened by a box of 'radius' pixels applied twice
//       (a tent K(j) = radius - |j|, normalized), along x and along y
//   g = radius * depth * grad B, by central differences (depth is negative
//       for the direction Down)
//   shade = (-g . light.xy + light.z) / sqrt(|g|^2 + 1), the Lambert term
//       of the surface normal (-g, 1) and the light
//   highlight = (shade - light.z) / (1 - light.z), shadow = (light.z -
//       shade) / light.z, both clamped to 0..1
// and the highlight and shadow colours are blended into the layer colour
// with their blend modes at highlight / shadow * opacity, on the covered
// part of a pixel only: the bevel lies inside the layer, the coverage stays.
//
// Passes 0 to 3 compute radius * grad B on a grid of uGrid texels, which
// PsdBevel makes the logical (document) pixels: the maths was fitted there,
// and a finer grid would change the profile of the edge.
//   0 the tent along the row             of the alpha of 'source'
//   1 radius * its derivative, same row  of the alpha of 'source'
//   2 the tent along the column          of pass 1: the x component
//   3 radius * its derivative, column    of pass 0: the y component
//   4 the shading and the blend at the resolution of the canvas
// Picture.toImageSync() may store 8 bits per channel whatever the target
// format, so passes 0 to 3 write 24-bit fixed point into the RGB channels of
// an opaque texel (enc/dec). Nothing lies beyond the grid.
//
// The float uniform order must match _PsdBevelState._paint().

#include <flutter/runtime_effect.glsl>

precision highp float;

uniform vec2 uSize;             // output size in the units of the canvas
uniform vec2 uGrid;             // texels of the field
uniform float uPass;
uniform float uRadius;          // half-width of the tent, in grid texels
uniform float uDepth;           // negative for the direction Down
uniform vec3 uLight;            // unit vector to the light: x right, y down, z up
uniform vec4 uHighlight;        // straight colour, opacity in a
uniform vec4 uShadow;
uniform float uHighlightMode;   // the numbering of psd_blend.frag; -1 for Normal
uniform float uShadowMode;

uniform sampler2D source;       // the layer (premultiplied); passes 2 and 3: pass 1, 0
uniform sampler2D gradX;        // pass 2
uniform sampler2D gradY;        // pass 3

out vec4 fragColor;

const int MAX_RADIUS = 250;     // PsdBevel keeps the radius below it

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

// Range of the encoded values: the tent is within 0..1, the derivative times
// the radius within -1..1
const float ENC_LO = -2.0;
const float ENC_HI = 2.0;

vec4 enc(float v) {
  float x = clamp((v - ENC_LO) / (ENC_HI - ENC_LO), 0.0, 1.0);
  float n = floor(x * 16777215.0 + 0.5);
  float r = floor(n / 65536.0);
  n -= r * 65536.0;
  float g = floor(n / 256.0);
  float b = n - g * 256.0;
  return vec4(r / 255.0, g / 255.0, b / 255.0, 1.0);
}

float dec(vec4 c) {
  vec3 q = floor(c.rgb * 255.0 + 0.5);
  float n = q.r * 65536.0 + q.g * 256.0 + q.b;
  return ENC_LO + (ENC_HI - ENC_LO) * n / 16777215.0;
}

// The tent at the offset j, not normalized
float tent(float j, float r) {
  return max(0.0, r - abs(j));
}

// Passes 0 to 3 at a grid texel
float field(vec2 texel) {
  bool column = uPass > 1.5;
  bool derivative = (uPass > 0.5 && uPass < 1.5) || uPass > 2.5;
  float r = clamp(uRadius, 1.0, float(MAX_RADIUS));
  // The largest offset the tent covers, and the sum of its weights
  float n = ceil(r) - 1.0;
  float norm = r * (2.0 * n + 1.0) - n * (n + 1.0);
  float sum = 0.0;
  for (int i = 0; i <= 2 * MAX_RADIUS + 2; ++i) {
    float j = float(i) - n - 1.0;
    if (j > n + 1.0) {
      break;
    }
    vec2 s = column ? vec2(texel.x, texel.y + j) : vec2(texel.x + j, texel.y);
    if (s.x >= 0.0 && s.y >= 0.0 && s.x < uGrid.x && s.y < uGrid.y) {
      vec4 value = texture(source, (s + 0.5) / uGrid);
      // Central difference of the tent: (B(x + 1) - B(x - 1)) / 2
      float weight = derivative ? r * (tent(j - 1.0, r) - tent(j + 1.0, r)) / 2.0 : tent(j, r);
      sum += weight * (column ? dec(value) : value.a);
    }
  }
  return sum / norm;
}

vec2 gradientAt(vec2 texel) {
  vec2 at = (clamp(texel, vec2(0.0), uGrid - 1.0) + 0.5) / uGrid;
  return vec2(dec(texture(gradX, at)), dec(texture(gradY, at)));
}

// radius * grad B at a position on the grid, bilinear between its texels
vec2 gradient(vec2 pos) {
  vec2 p = pos - 0.5;
  vec2 lo = floor(p);
  vec2 f = p - lo;
  return mix(mix(gradientAt(lo), gradientAt(lo + vec2(1.0, 0.0)), f.x),
             mix(gradientAt(lo + vec2(0.0, 1.0)), gradientAt(lo + 1.0), f.x), f.y);
}

vec4 shaded(vec2 uv) {
  vec2 g = uDepth * gradient(uv * uGrid);
  float shade = (-dot(g, uLight.xy) + uLight.z) / sqrt(dot(g, g) + 1.0);
  float highlight = clamp((shade - uLight.z) / max(1.0 - uLight.z, 1e-6), 0.0, 1.0);
  float shadow = clamp((uLight.z - shade) / max(uLight.z, 1e-6), 0.0, 1.0);

  vec4 layer = texture(source, uv);
  vec3 c = layer.a > 0.0 ? layer.rgb / layer.a : vec3(0.0);
  int shadowMode = int(floor(uShadowMode + 0.5));
  int highlightMode = int(floor(uHighlightMode + 0.5));
  c = mix(c, blendColor(shadowMode, c, uShadow.rgb), shadow * uShadow.a);
  c = mix(c, blendColor(highlightMode, c, uHighlight.rgb), highlight * uHighlight.a);
  return vec4(c * layer.a, layer.a);
}

void main() {
  vec2 uv = FlutterFragCoord().xy / uSize;
  fragColor = uPass > 3.5 ? shaded(uv) : enc(field(floor(uv * uGrid)));
}
