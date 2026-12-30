#version 440

// Outer Glow layer effect (OrGl) as ShaderEffect passes, and the drop shadow
// of a layer that has a glow (Photoshop stacks shadow, glow, layer, so the
// shadow cannot stay in the layer's own layer.effect there). The exporter
// (QPsdQmlExporterPlugin::appendWithOuterGlow) puts the passes behind the
// layer; 'source' is the layer with a transparent margin wide enough for the
// effect. The maths is the one of QPsdView (src/psdwidget/qpsdabstractitem.cpp:
// paintEffectsBehind), with the softening of its shadows for the glow too:
//   spread: the layer alpha grown by 'spread' pixels of 3-4 chamfer distance
//   from the pixels the layer covers by at least one half
//   moved by 'offset' whole pixels (the shadow only)
//   softened by a box as wide as 'blur', applied twice (a tent). QPsdView
//   takes a Gaussian of a third of the size for the glow; against the Image
//   Data of psd-zoo effect/combined_3 (size 15, the only file that shows a
//   glow) the tent leaves half of its error (RMSE 0.21 and 0.41 levels)
//   divided by the contour range, where the inner part saturates
// Pass 0: distance along the row, pass 1: distance along the column and the
// grown alpha (both only with a spread), pass 2: horizontal softening and
// offset, pass 3: vertical softening and offset, knocked out by the layer and
// tinted (the visible output, premultiplied). The blend with the backdrop is
// the one of blend.frag.
// All distances are in texels of the padded texture (texW x texH).

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    int ogPass;
    float spread;         // pixels the alpha is grown by
    float blur;           // width of the box
    float texW;           // texel size of 'source' (and of 'image')
    float texH;
    vec2 offset;          // whole texels, y down
    float range;          // contour range, 0-1
    float contentOpacity; // opacity the layer is drawn at over the effect
    float knockout;       // 1 when the layer knocks the effect out
    vec4 effectColor;     // premultiplied by Qt Quick
    float effectOpacity;
};

layout(binding = 1) uniform sampler2D source; // the layer
layout(binding = 2) uniform sampler2D image;  // previous pass (r channel)

const int MAX_SIZE = 250; // Photoshop's largest size

// Layer alpha at a texel; zero beyond the texture
float alphaAt(float x, float y)
{
    if (x < 0.0 || y < 0.0 || x >= texW || y >= texH)
        return 0.0;
    return texture(source, vec2((x + 0.5) / texW, (y + 0.5) / texH)).a;
}

// Previous pass value at a texel; 'outside' beyond the texture
float passAt(float x, float y, float outside)
{
    if (x < 0.0 || y < 0.0 || x >= texW || y >= texH)
        return outside;
    return texture(image, vec2((x + 0.5) / texW, (y + 0.5) / texH)).r;
}

// The unmoved, unsoftened effect at a texel
float fieldAt(float x, float y)
{
    return spread > 0.0 ? passAt(x, y, 0.0) : alphaAt(x, y);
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

    if (ogPass < 2) {
        // Distance to the nearest covered pixel, searched as far as the
        // spread reaches
        float d = min(ceil(spread) + 1.0, float(MAX_SIZE) + 1.0);
        for (int i = 0; i <= MAX_SIZE; ++i) {
            float k = float(i);
            if (k >= d)
                break;
            if (ogPass == 0) {
                if (alphaAt(texel.x - k, texel.y) >= 0.5 || alphaAt(texel.x + k, texel.y) >= 0.5)
                    d = k;
            } else {
                d = min(d, chamfer(passAt(texel.x, texel.y - k, 1000.0), k));
                d = min(d, chamfer(passAt(texel.x, texel.y + k, 1000.0), k));
            }
        }
        float value = d;
        if (ogPass == 1)
            value = max(alphaAt(texel.x, texel.y), clamp(spread + 0.5 - d, 0.0, 1.0));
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
        field += w * (ogPass == 2 ? fieldAt(p.x + m, texel.y) : passAt(texel.x, p.y + m, 0.0));
    }
    if (ogPass == 2) {
        fragColor = vec4(field, 0.0, 0.0, 1.0);
        return;
    }

    field = clamp(field / range, 0.0, 1.0);
    // The layer, drawn over the effect at coverage * contentOpacity, already
    // hides that much of it; what is left makes up a full knockout
    float coverage = alphaAt(texel.x, texel.y);
    float open = 1.0 - coverage * contentOpacity;
    if (knockout > 0.5)
        field *= open > 0.0 ? clamp((1.0 - coverage) / open, 0.0, 1.0) : 0.0;
    fragColor = effectColor * (field * effectOpacity * qt_Opacity);
}
