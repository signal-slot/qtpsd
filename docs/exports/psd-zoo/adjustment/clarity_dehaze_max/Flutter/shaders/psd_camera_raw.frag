#version 460 core

// Camera Raw filter adjustment (clrd: Clarity and Dehaze) for Flutter
// (FragmentProgram). Port of the QtQuick cameraraw.frag chain: the
// PsdCameraRaw widget (psd_camera_raw.dart) samples the layers below into an
// image at run time and runs this shader once per pass with a different
// crPass. The maths is the one of QPsdView (src/psdgui/qpsdadjustments.cpp:
// applyClarity, applyDehaze), which was fitted against the Photoshop
// composites of the psd-zoo adjustment files.
//
// Differences to the QtQuick chain, all for the Flutter engine:
// - Picture.toImageSync() may ignore a float target format (Skia's CPU
//   backend stores 8 bits per channel), so every intermediate value is stored
//   as 24-bit fixed point in the RGB channels of an opaque texel (enc/dec).
// - An intermediate with several values (the colour and dark channel, the
//   guided filter terms) packs them side by side: value k of texel (x, y) of
//   a w x h grid is texel (k * w + x, y) of the image.
// - The clarity and rim steps change colours per pixel; instead of storing
//   them, every pass that needs them recomputes them from the layers below
//   and the stored blurred luma (baseAt, rimAt).
// - The passes run on the canvas grid (canvasW x canvasH, logical pixels);
//   only the final pass runs at the device resolution of the layers below.
//
// The float uniform order must match _PsdCameraRawState._uniformNames.

#include <flutter/runtime_effect.glsl>

precision highp float;

uniform vec2 uSize;          // output size: texels, or the logical size for the final pass
uniform float crPass;
uniform float canvasW;       // canvas grid (logical pixels)
uniform float canvasH;
uniform float inW;           // grid of one value of 'image'
uniform float inH;
uniform float inComps;       // values packed side by side in 'image'
uniform float outW;          // grid of one value of the output
uniform float dirX;          // separable pass direction: 1 horizontal, 0 vertical
uniform float lumaIn;        // blur pass: 1 = blur the luma of the clarity result
uniform float sigma;         // Gaussian sigma, in grid texels
uniform float radius;        // window radius, in grid texels
uniform float cell;          // block size of the luma downsample, in canvas texels
uniform float lowW;          // grid of the blurred low-resolution luma
uniform float lowH;
uniform float clarityStrength; // 0: no clarity
uniform float rimStrength;     // 0: no rim step
uniform float strength;      // omega (transmission) or haze strength (final)
uniform float expo;          // brightness exponent k (dehaze transmission)
uniform float eps;           // guided filter regularisation
uniform float finalMode;     // 0: base colour, 1: positive dehaze, 2: negative dehaze
uniform float adjWeight;     // layer opacity
uniform float useWeightMask;

uniform sampler2D source;     // the layers below (premultiplied, device resolution)
uniform sampler2D image;      // the pass input (encoded), the coefficients in the final pass
uniform sampler2D low;        // blurred low-resolution luma (encoded, lowW x lowH)
uniform sampler2D rim;        // Gaussian-blurred luma for the rim step (encoded, canvas grid)
uniform sampler2D light;      // atmospheric light: 4 x 1 encoded (r, g, b, dark)
uniform sampler2D weightMask; // canvas-sized weight mask

out vec4 fragColor;

const int MAX_TAPS = 128; // window length bound of blur / box passes
const int MAX_CELL = 64;  // block side bound of the luma downsample
const int REDUCE = 8;     // block side of the atmospheric light reduction

// Range of the encoded values (the guided filter coefficients stay well
// inside it); 24 bits give a step of 7.6e-6
const float ENC_LO = -64.0;
const float ENC_HI = 64.0;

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

float luma(vec3 c) {
  return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b;
}

vec4 unpremul(vec4 c) {
  return vec4(c.a > 0.0 ? c.rgb / c.a : vec3(0.0), c.a);
}

// Value k of 'image' at grid texel (x, y)
float imageValue(float k, float x, float y) {
  return dec(texture(image, vec2((k * inW + x + 0.5) / (inW * inComps), (y + 0.5) / inH)));
}

float lowAt(float x, float y) {
  return dec(texture(low, vec2((x + 0.5) / lowW, (y + 0.5) / lowH)));
}

float rimBlurAt(vec2 t) {
  return dec(texture(rim, (t + 0.5) / vec2(canvasW, canvasH)));
}

vec3 lightColor() {
  vec3 a = vec3(dec(texture(light, vec2(0.125, 0.5))),
                dec(texture(light, vec2(0.375, 0.5))),
                dec(texture(light, vec2(0.625, 0.5))));
  return max(a, vec3(1.0 / 255.0));
}

// Standard normal CDF (Abramowitz & Stegun 7.1.26 erf, |error| < 1.5e-7).
// |z| is capped: phi is 0 or 1 there, and exp() of a huge negative number
// is not 0 on every backend.
float phi(float z) {
  float x = min(abs(z) * 0.70710678, 8.0);
  float t = 1.0 / (1.0 + 0.3275911 * x);
  float y = 1.0 - (((((1.061405429 * t - 1.453152027) * t) + 1.421413741) * t
                    - 0.284496736) * t + 0.254829592) * t * exp(-x * x);
  return 0.5 * (1.0 + (z < 0.0 ? -y : y));
}

// Scales the colour by newLuma / luma (keeps hue and saturation), as
// scaleToLuma() of QPsdView
vec3 scaleToLuma(vec3 c, float y, float newY) {
  float ratio = y > 1e-4 ? max(0.0, newY) / y : 1.0;
  return clamp(c * ratio, 0.0, 1.0);
}

// Bilinear sample of the low-resolution luma at a low-res texel position
// (texel centres at k + 0.5, edges clamped), as the linear filtering of a
// texture
float lowLuma(vec2 pos) {
  vec2 p = pos - 0.5;
  vec2 p0 = floor(p);
  vec2 f = p - p0;
  vec2 lo = clamp(p0, vec2(0.0), vec2(lowW - 1.0, lowH - 1.0));
  vec2 hi = clamp(p0 + 1.0, vec2(0.0), vec2(lowW - 1.0, lowH - 1.0));
  float a = lowAt(lo.x, lo.y);
  float b = lowAt(hi.x, lo.y);
  float c = lowAt(lo.x, hi.y);
  float d = lowAt(hi.x, hi.y);
  return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// The layers below with positive clarity applied, unpremultiplied:
// Y' = Y + s * (Y - G(Y)) * w(Y), w a midtone bump centred at 0.79 (sd 0.225
// below, 0.04 above). 'pos' is the position on the canvas grid.
vec4 baseColor(vec2 srcUv, vec2 pos) {
  vec4 c = unpremul(texture(source, srcUv));
  if (clarityStrength <= 0.0) {
    return c;
  }
  float y = luma(c.rgb);
  float blurred = lowLuma(pos / cell);
  float z = (y - 0.79) / (y < 0.79 ? 0.225 : 0.04);
  float newY = y + clarityStrength * (y - blurred) * exp(-z * z);
  return vec4(scaleToLuma(c.rgb, y, newY), c.a);
}

// Darken-only local contrast step of positive dehaze:
// Y' = Y + s * min(0, Y - G13(Y)), on the colour of baseColor
vec4 rimColor(vec2 srcUv, vec2 pos, vec2 t) {
  vec4 c = baseColor(srcUv, pos);
  if (rimStrength <= 0.0) {
    return c;
  }
  float y = luma(c.rgb);
  float blurred = rimBlurAt(t);
  return vec4(scaleToLuma(c.rgb, y, y + rimStrength * min(0.0, y - blurred)), c.a);
}

vec2 canvasUv(vec2 t) {
  return (t + 0.5) / vec2(canvasW, canvasH);
}

vec4 baseAt(vec2 t) {
  return baseColor(canvasUv(t), t + 0.5);
}

vec4 rimAt(vec2 t) {
  return rimColor(canvasUv(t), t + 0.5, t);
}

// Box mean of the source luma over a cell x cell block of canvas texels
float passDownLuma(vec2 t) {
  float x0 = t.x * cell;
  float y0 = t.y * cell;
  float sum = 0.0;
  float count = 0.0;
  for (int j = 0; j < MAX_CELL; ++j) {
    float y = y0 + float(j);
    if (float(j) >= cell || y >= canvasH) {
      break;
    }
    for (int i = 0; i < MAX_CELL; ++i) {
      float x = x0 + float(i);
      if (float(i) >= cell || x >= canvasW) {
        break;
      }
      sum += luma(unpremul(texture(source, canvasUv(vec2(x, y)))).rgb);
      count += 1.0;
    }
  }
  return sum / max(count, 1.0);
}

// Separable Gaussian with the borders extended by replication: each texel
// gets the Gaussian mass of its pixel interval, the edge texels also the
// tails beyond the border
float passBlur(vec2 t) {
  bool horizontal = dirX > 0.5;
  float n = horizontal ? inW : inH;
  float p = horizontal ? t.x : t.y;
  float j0 = max(0.0, p - radius);
  float j1 = min(n - 1.0, p + radius);
  float sum = 0.0;
  float wsum = 0.0;
  for (int i = 0; i < MAX_TAPS; ++i) {
    float j = j0 + float(i);
    if (j > j1) {
      break;
    }
    float lo = j <= 0.0 ? -1e6 : (j - 0.5 - p) / sigma;
    float hi = j >= n - 1.0 ? 1e6 : (j + 0.5 - p) / sigma;
    float w = phi(hi) - phi(lo);
    vec2 s = horizontal ? vec2(j, t.y) : vec2(t.x, j);
    float v = lumaIn > 0.5 ? luma(baseAt(s).rgb) : imageValue(0.0, s.x, s.y);
    sum += w * v;
    wsum += w;
  }
  return sum / max(wsum, 1e-6);
}

// Value k of (colour, dark channel) of the clarity result; the dark channel
// is the 3x3 minimum of min(r, g, b)
float passDark(float k, vec2 t) {
  if (k < 2.5) {
    vec3 c = baseAt(t).rgb;
    return k < 0.5 ? c.r : (k < 1.5 ? c.g : c.b);
  }
  float dark = 1e6;
  for (int dy = -1; dy <= 1; ++dy) {
    for (int dx = -1; dx <= 1; ++dx) {
      vec2 s = t + vec2(float(dx), float(dy));
      if (s.x >= 0.0 && s.y >= 0.0 && s.x < canvasW && s.y < canvasH) {
        vec3 c = baseAt(s).rgb;
        dark = min(dark, min(c.r, min(c.g, c.b)));
      }
    }
  }
  return dark;
}

// Atmospheric light: the mean colour of the texels with the brightest dark
// channel, reduced block by block down to one texel
float passReduce(float k, vec2 t) {
  float x0 = t.x * float(REDUCE);
  float y0 = t.y * float(REDUCE);
  float best = -1.0;
  for (int j = 0; j < REDUCE; ++j) {
    for (int i = 0; i < REDUCE; ++i) {
      float x = x0 + float(i);
      float y = y0 + float(j);
      if (x < inW && y < inH) {
        best = max(best, imageValue(3.0, x, y));
      }
    }
  }
  if (k > 2.5) {
    return best;
  }
  float sum = 0.0;
  float count = 0.0;
  for (int j = 0; j < REDUCE; ++j) {
    for (int i = 0; i < REDUCE; ++i) {
      float x = x0 + float(i);
      float y = y0 + float(j);
      if (x < inW && y < inH && imageValue(3.0, x, y) >= best - 1.0 / 255.0) {
        sum += imageValue(k, x, y);
        count += 1.0;
      }
    }
  }
  return sum / max(count, 1.0);
}

// Value k of the raw transmission t = 1 - omega * dark(I / A) * V^k packed
// with the guide I = luma for the guided filter: (I, t, I * t, I * I)
float passTrans(float k, vec2 t) {
  vec4 c = rimAt(t);
  float I = luma(c.rgb);
  if (k < 0.5) {
    return I;
  }
  if (k > 2.5) {
    return I * I;
  }
  vec3 A = lightColor();
  float dark = 1e6;
  for (int dy = -1; dy <= 1; ++dy) {
    for (int dx = -1; dx <= 1; ++dx) {
      vec2 s = t + vec2(float(dx), float(dy));
      if (s.x >= 0.0 && s.y >= 0.0 && s.x < canvasW && s.y < canvasH) {
        vec3 n = rimAt(s).rgb / A;
        dark = min(dark, min(n.r, min(n.g, n.b)));
      }
    }
  }
  vec3 norm = c.rgb / A;
  float v = clamp(max(norm.r, max(norm.g, norm.b)), 0.0, 1.0);
  float bright = expo > 0.0 ? pow(v, expo) : 1.0;
  float tr = 1.0 - strength * dark * bright;
  return k < 1.5 ? tr : I * tr;
}

// Separable box mean of value k with the window clipped at the borders
float passBox(float k, vec2 t) {
  bool horizontal = dirX > 0.5;
  float n = horizontal ? inW : inH;
  float p = horizontal ? t.x : t.y;
  float j0 = max(0.0, p - radius);
  float j1 = min(n - 1.0, p + radius);
  float sum = 0.0;
  float count = 0.0;
  for (int i = 0; i < MAX_TAPS; ++i) {
    float j = j0 + float(i);
    if (j > j1) {
      break;
    }
    sum += horizontal ? imageValue(k, j, t.y) : imageValue(k, t.x, j);
    count += 1.0;
  }
  return sum / max(count, 1.0);
}

// Guided filter coefficients a = cov / (var + eps), b = mean_t - a * mean_I
float passCoef(float k, vec2 t) {
  float mI = imageValue(0.0, t.x, t.y);
  float mt = imageValue(1.0, t.x, t.y);
  float mIt = imageValue(2.0, t.x, t.y);
  float mII = imageValue(3.0, t.x, t.y);
  float a = (mIt - mI * mt) / (mII - mI * mI + eps);
  return k < 0.5 ? a : mt - a * mI;
}

// The adjusted colour at device resolution, mixed with the layers below by
// the layer opacity and the weight mask
vec4 passFinal(vec2 uv) {
  vec4 orig = unpremul(texture(source, uv));
  vec2 pos = uv * vec2(canvasW, canvasH);
  vec2 t = min(floor(pos), vec2(canvasW - 1.0, canvasH - 1.0));
  vec4 c = rimColor(uv, pos, t);
  vec3 result = c.rgb;
  if (finalMode > 1.5) {
    // Negative dehaze adds haze: J = I + (A - I) * s'
    vec3 A = lightColor();
    float minA = min(A.r, min(A.g, A.b));
    float pixelMin = min(c.r, min(c.g, c.b));
    float w = min(1.0, strength * pow(max(0.0, pixelMin / minA), 0.3));
    result = c.rgb + (A - c.rgb) * w;
  } else if (finalMode > 0.5) {
    // Positive dehaze: J = (I - A) / max(t, 0.1) + A with t the guided
    // filter output mean_a * I + mean_b
    vec3 A = lightColor();
    float tr = imageValue(0.0, t.x, t.y) * luma(c.rgb) + imageValue(1.0, t.x, t.y);
    result = (c.rgb - A) / max(tr, 0.1) + A;
  }
  result = clamp(result, 0.0, 1.0);

  float w = adjWeight;
  if (useWeightMask > 0.5) {
    w *= texture(weightMask, uv).r;
  }
  vec3 color = mix(orig.rgb, result, clamp(w, 0.0, 1.0));
  return vec4(color * orig.a, orig.a);
}

void main() {
  vec2 coord = FlutterFragCoord().xy;
  int pass = int(crPass + 0.5);
  // Value k of grid texel t
  vec2 texel = floor(coord);
  float k = floor(texel.x / outW);
  vec2 t = vec2(texel.x - k * outW, texel.y);
  // Passes: 0 down, 1 blur, 2 dark, 3 reduce, 4 trans, 5 box, 6 coef, 7 final
  float v = 0.0;
  switch (pass) {
    case 0:
      v = passDownLuma(t);
      break;
    case 1:
      v = passBlur(t);
      break;
    case 2:
      v = passDark(k, t);
      break;
    case 3:
      v = passReduce(k, t);
      break;
    case 4:
      v = passTrans(k, t);
      break;
    case 5:
      v = passBox(k, t);
      break;
    case 6:
      v = passCoef(k, t);
      break;
    default:
      break;
  }
  fragColor = pass == 7 ? passFinal(coord / uSize) : enc(v);
}
