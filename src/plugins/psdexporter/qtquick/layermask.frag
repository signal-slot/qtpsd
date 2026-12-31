#version 440

// Raster layer mask as a layer.effect of a shape, text or group layer's item:
// the layer times the mask value, as Photoshop applies a layer mask. (The
// mask of MultiEffect is a threshold: a step by default, a smoothstep at its
// widest, so partly masked pixels come out wrong.)
// 'maskSource' covers the same area as the item; its alpha is the mask value
// with the mask's density and default colour applied
// (QPsdQmlExporterPlugin::traverseTree()).

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
};

layout(binding = 1) uniform sampler2D source;     // the layer (premultiplied)
layout(binding = 2) uniform sampler2D maskSource;

void main()
{
    fragColor = texture(source, qt_TexCoord0)
        * (texture(maskSource, qt_TexCoord0).a * qt_Opacity);
}
