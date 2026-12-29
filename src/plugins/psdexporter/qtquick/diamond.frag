#version 440

// Photoshop diamond gradient fill (GdFl Type Dmnd) as a ShaderEffect. The
// exporter (QPsdQmlExporterPlugin::diamondFillEffect) passes the geometry
// qtpsd decodes (QPsdShapeLayerItem::fillGradient()) and the gradient's
// colour/opacity ramp as a 1-D LUT image (reverse and the interpolation
// method already applied), sampled with nearest filtering.
// The parameter follows QPsdView's diamond brush (src/psdgui/
// qpsdshapelayeritem.cpp brushFromSampledGradient): Photoshop samples the
// diamond at integer pixel coordinates, (x, y) is turned about the centre by
// the angle and t = (|rx| + |ry|) / extent, extent = max(w, h) / 2 * scale.
//
// coverage = 0: the fill covers the item (a fill layer without a path).
// coverage = 1: the effect is the layer.effect of a white fill-only shape;
// its alpha clips the fill to the shape path.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float docW;       // item size in document pixels (the item is at the
    float docH;       // layer rect)
    float centerX;    // gradient centre relative to the layer rect
    float centerY;
    float cosA;       // the gradient angle
    float sinA;
    float extent;     // L1 distance from position 0 to 1, in document pixels
    float lutSize;    // texels of 'lut'
    float coverage;   // 1: multiply by the alpha of 'source'
    float dither;     // 1: Photoshop's Dither option
};

layout(binding = 1) uniform sampler2D lut;    // lutSize x 1, premultiplied
layout(binding = 2) uniform sampler2D source; // the shape (coverage = 1)

void main()
{
    // Pixel (i, j) of the layer rect is sampled at (i, j), not at its centre
    vec2 p = qt_TexCoord0 * vec2(docW, docH) - 0.5;
    float dx = p.x - centerX;
    float dy = p.y - centerY;
    float rx = dx * cosA - dy * sinA;
    float ry = dx * sinA + dy * cosA;
    float t = clamp((abs(rx) + abs(ry)) / max(extent, 1e-6), 0.0, 1.0);
    float index = floor(t * (lutSize - 1.0) + 0.5);
    vec4 color = texture(lut, vec2((index + 0.5) / lutSize, 0.5));
    if (dither > 0.5) {
        // Up to half an 8-bit level of noise, as dithering breaks up banding
        float n = fract(sin(dot(floor(qt_TexCoord0 * vec2(docW, docH)), vec2(12.9898, 78.233))) * 43758.5453);
        color.rgb = clamp(color.rgb + (n - 0.5) / 255.0 * color.a, 0.0, color.a);
    }
    if (coverage > 0.5)
        color *= texture(source, qt_TexCoord0).a;
    fragColor = color * qt_Opacity;
}
