#version 440

// Camera Raw filter adjustment (clrd: Clarity and Dehaze) as a chain of
// ShaderEffect passes. Every pass runs this shader with a different crPass;
// the exporter (QPsdQmlExporterPlugin::applyAdjustmentLayer) wires the passes
// through ShaderEffectSource textures. The maths is the one of QPsdView
// (src/psdgui/qpsdadjustments.cpp: applyClarity, applyDehaze), which was
// fitted against the Photoshop composites of the psd-zoo adjustment files.
// All sizes and radii are in canvas pixels; every intermediate texture is
// rendered at an explicit textureSize, so texel centres are sampled exactly.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    int crPass;
    float imgPremul;  // 1: 'image' holds premultiplied colour (the layers below)
    float lumaIn;     // blur pass: 1 = blur the luma of 'image', 0 = its channels
    float inW;        // texel size of 'image'
    float inH;
    float outW;       // texel size of this pass' output texture
    float outH;
    float dirX;       // separable pass direction (1, 0) or (0, 1)
    float dirY;
    float sigma;      // Gaussian sigma, in input texels
    float radius;     // window radius, in input texels
    float cell;       // block size of a downsample / reduce pass, in input texels
    float lowW;       // clarity: texel size of the blurred low-resolution luma
    float lowH;
    float strength;   // clarity / rim strength, omega, or haze strength
    float expo;       // brightness exponent k (dehaze transmission)
    float eps;        // guided filter regularisation
    float finalMode;  // 0: image as is, 1: positive dehaze, 2: negative dehaze
    float adjWeight;  // layer opacity
    float useWeightMask;
};

layout(binding = 1) uniform sampler2D source;     // the layers below (premultiplied)
layout(binding = 2) uniform sampler2D image;      // the pass input
layout(binding = 3) uniform sampler2D aux;        // a second input (blur, box means)
layout(binding = 4) uniform sampler2D light;      // 1x1 atmospheric light
layout(binding = 5) uniform sampler2D weightMask; // canvas-sized weight mask

const int PASS_DOWN_LUMA = 0;
const int PASS_BLUR      = 1;
const int PASS_CLARITY   = 2;
const int PASS_DARK      = 3;
const int PASS_REDUCE    = 4;
const int PASS_RIM       = 5;
const int PASS_TRANS     = 6;
const int PASS_BOX       = 7;
const int PASS_COEF      = 8;
const int PASS_FINAL     = 9;

const int MAX_TAPS = 512; // window length bound of blur / box passes
const int MAX_CELL = 64;  // block side bound of downsample / reduce passes

float luma(vec3 c)
{
    return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b;
}

vec4 unpremul(vec4 c)
{
    return vec4(c.a > 0.0 ? c.rgb / c.a : vec3(0.0), c.a);
}

// Colour of 'image' at a texel, unpremultiplied
vec4 imageAt(vec2 uv)
{
    vec4 c = texture(image, uv);
    return imgPremul > 0.5 ? unpremul(c) : c;
}

vec2 texelUv(float x, float y)
{
    return vec2((x + 0.5) / inW, (y + 0.5) / inH);
}

// Standard normal CDF (Abramowitz & Stegun 7.1.26 erf, |error| < 1.5e-7)
float phi(float z)
{
    float x = abs(z) * 0.70710678;
    float t = 1.0 / (1.0 + 0.3275911 * x);
    float y = 1.0 - (((((1.061405429 * t - 1.453152027) * t) + 1.421413741) * t
                      - 0.284496736) * t + 0.254829592) * t * exp(-x * x);
    return 0.5 * (1.0 + (z < 0.0 ? -y : y));
}

// Scales the colour by newLuma / luma (keeps hue and saturation), as
// scaleToLuma() of QPsdView
vec3 scaleToLuma(vec3 c, float y, float newY)
{
    float ratio = y > 1e-4 ? max(0.0, newY) / y : 1.0;
    return clamp(c * ratio, 0.0, 1.0);
}

vec3 lightColor()
{
    return max(texture(light, vec2(0.5, 0.5)).rgb, vec3(1.0 / 255.0));
}

void main()
{
    vec2 uv = qt_TexCoord0;
    vec2 outTexel = floor(uv * vec2(outW, outH));

    if (crPass == PASS_DOWN_LUMA) {
        // Box mean of the luma over a cell x cell block of input texels
        float x0 = outTexel.x * cell;
        float y0 = outTexel.y * cell;
        float sum = 0.0;
        float count = 0.0;
        for (int j = 0; j < MAX_CELL; ++j) {
            float y = y0 + float(j);
            if (float(j) >= cell || y >= inH)
                break;
            for (int i = 0; i < MAX_CELL; ++i) {
                float x = x0 + float(i);
                if (float(i) >= cell || x >= inW)
                    break;
                sum += luma(imageAt(texelUv(x, y)).rgb);
                count += 1.0;
            }
        }
        fragColor = vec4(sum / max(count, 1.0), 0.0, 0.0, 1.0);
        return;
    }

    if (crPass == PASS_BLUR) {
        // Separable Gaussian with the borders extended by replication: each
        // texel gets the Gaussian mass of its pixel interval, the edge texels
        // also the tails beyond the border
        bool horizontal = dirX > 0.5;
        float n = horizontal ? inW : inH;
        float p = horizontal ? outTexel.x : outTexel.y;
        float j0 = max(0.0, p - radius);
        float j1 = min(n - 1.0, p + radius);
        vec4 sum = vec4(0.0);
        float wsum = 0.0;
        for (int i = 0; i < MAX_TAPS; ++i) {
            float j = j0 + float(i);
            if (j > j1)
                break;
            float lo = j <= 0.0 ? -1e6 : (j - 0.5 - p) / sigma;
            float hi = j >= n - 1.0 ? 1e6 : (j + 0.5 - p) / sigma;
            float w = phi(hi) - phi(lo);
            vec2 tuv = horizontal ? vec2((j + 0.5) / inW, uv.y) : vec2(uv.x, (j + 0.5) / inH);
            vec4 v = lumaIn > 0.5 ? vec4(luma(imageAt(tuv).rgb), 0.0, 0.0, 1.0) : texture(image, tuv);
            sum += w * v;
            wsum += w;
        }
        fragColor = sum / max(wsum, 1e-6);
        return;
    }

    if (crPass == PASS_CLARITY) {
        // Positive clarity: Y' = Y + s * (Y - G(Y)) * w(Y), w a midtone bump
        // centred at 0.79 (sd 0.225 below, 0.04 above)
        vec4 c = imageAt(uv);
        float y = luma(c.rgb);
        vec2 px = uv * vec2(inW, inH);
        float blurred = texture(aux, px / cell / vec2(lowW, lowH)).r;
        float z = (y - 0.79) / (y < 0.79 ? 0.225 : 0.04);
        float newY = y + strength * (y - blurred) * exp(-z * z);
        fragColor = vec4(scaleToLuma(c.rgb, y, newY), c.a);
        return;
    }

    if (crPass == PASS_DARK) {
        // Colour and dark channel (3x3 minimum of min(r, g, b))
        vec4 c = imageAt(uv);
        float dark = 1e6;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                float x = outTexel.x + float(dx);
                float y = outTexel.y + float(dy);
                if (x < 0.0 || y < 0.0 || x >= inW || y >= inH)
                    continue;
                vec3 n = imageAt(texelUv(x, y)).rgb;
                dark = min(dark, min(n.r, min(n.g, n.b)));
            }
        }
        fragColor = vec4(c.rgb, dark);
        return;
    }

    if (crPass == PASS_REDUCE) {
        // Atmospheric light: the mean colour of the texels with the brightest
        // dark channel, reduced block by block down to one texel
        float x0 = outTexel.x * cell;
        float y0 = outTexel.y * cell;
        float best = -1.0;
        for (int j = 0; j < MAX_CELL; ++j) {
            float y = y0 + float(j);
            if (float(j) >= cell || y >= inH)
                break;
            for (int i = 0; i < MAX_CELL; ++i) {
                float x = x0 + float(i);
                if (float(i) >= cell || x >= inW)
                    break;
                best = max(best, texture(image, texelUv(x, y)).a);
            }
        }
        vec3 sum = vec3(0.0);
        float count = 0.0;
        for (int j = 0; j < MAX_CELL; ++j) {
            float y = y0 + float(j);
            if (float(j) >= cell || y >= inH)
                break;
            for (int i = 0; i < MAX_CELL; ++i) {
                float x = x0 + float(i);
                if (float(i) >= cell || x >= inW)
                    break;
                vec4 v = texture(image, texelUv(x, y));
                if (v.a >= best - 1.0 / 255.0) {
                    sum += v.rgb;
                    count += 1.0;
                }
            }
        }
        fragColor = vec4(sum / max(count, 1.0), best);
        return;
    }

    if (crPass == PASS_RIM) {
        // Darken-only local contrast step of positive dehaze:
        // Y' = Y + s * min(0, Y - G13(Y))
        vec4 c = imageAt(uv);
        float y = luma(c.rgb);
        float blurred = texture(aux, uv).r;
        fragColor = vec4(scaleToLuma(c.rgb, y, y + strength * min(0.0, y - blurred)), c.a);
        return;
    }

    if (crPass == PASS_TRANS) {
        // Raw transmission t = 1 - omega * dark(I / A) * V^k, packed with the
        // guide I = luma for the guided filter: (I, t, I * t, I * I)
        vec3 A = lightColor();
        vec4 c = imageAt(uv);
        float dark = 1e6;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                float x = outTexel.x + float(dx);
                float y = outTexel.y + float(dy);
                if (x < 0.0 || y < 0.0 || x >= inW || y >= inH)
                    continue;
                vec3 n = imageAt(texelUv(x, y)).rgb / A;
                dark = min(dark, min(n.r, min(n.g, n.b)));
            }
        }
        vec3 norm = c.rgb / A;
        float v = clamp(max(norm.r, max(norm.g, norm.b)), 0.0, 1.0);
        float bright = expo > 0.0 ? pow(v, expo) : 1.0;
        float t = 1.0 - strength * dark * bright;
        float I = luma(c.rgb);
        fragColor = vec4(I, t, I * t, I * I);
        return;
    }

    if (crPass == PASS_BOX) {
        // Separable box mean with the window clipped at the borders
        bool horizontal = dirX > 0.5;
        float n = horizontal ? inW : inH;
        float p = horizontal ? outTexel.x : outTexel.y;
        float j0 = max(0.0, p - radius);
        float j1 = min(n - 1.0, p + radius);
        vec4 sum = vec4(0.0);
        float count = 0.0;
        for (int i = 0; i < MAX_TAPS; ++i) {
            float j = j0 + float(i);
            if (j > j1)
                break;
            vec2 tuv = horizontal ? vec2((j + 0.5) / inW, uv.y) : vec2(uv.x, (j + 0.5) / inH);
            sum += texture(image, tuv);
            count += 1.0;
        }
        fragColor = sum / max(count, 1.0);
        return;
    }

    if (crPass == PASS_COEF) {
        // Guided filter coefficients a = cov / (var + eps), b = mean_t - a * mean_I
        vec4 m = texture(image, uv);
        float var = m.a - m.r * m.r;
        float cov = m.b - m.r * m.g;
        float a = cov / (var + eps);
        fragColor = vec4(a, m.g - a * m.r, 0.0, 1.0);
        return;
    }

    // PASS_FINAL: the adjusted colour, mixed with the layers below by the
    // layer opacity and the weight mask
    vec4 orig = unpremul(texture(source, uv));
    vec4 c = imageAt(uv);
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
        vec2 ab = texture(aux, uv).rg;
        float t = ab.x * luma(c.rgb) + ab.y;
        result = (c.rgb - A) / max(t, 0.1) + A;
    }
    result = clamp(result, 0.0, 1.0);

    float w = adjWeight;
    if (useWeightMask > 0.5)
        w *= texture(weightMask, uv).r;
    vec3 color = mix(orig.rgb, result, clamp(w, 0.0, 1.0));
    fragColor = vec4(color * orig.a, orig.a) * qt_Opacity;
}
