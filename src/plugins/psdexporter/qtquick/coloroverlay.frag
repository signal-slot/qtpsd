#version 440

// Normal-mode Color Overlay (SoFi) layer effect: the overlay colour replaces
// the RGB of every pixel of the layer, the layer's own alpha stays, and the
// overlay opacity mixes the colour with the original pixel. (MultiEffect's
// colorization would multiply the colour by the source luminance instead.)
// It is the layer.effect of the layer, so 'source' is the layer texture
// (premultiplied).

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 overlayColor;     // straight (not premultiplied) overlay colour
    float overlayOpacity;  // opacity of the overlay, 0-1
};

layout(binding = 1) uniform sampler2D source;

void main()
{
    vec4 layer = texture(source, qt_TexCoord0);
    vec3 overlaid = overlayColor.rgb * layer.a;
    fragColor = vec4(mix(layer.rgb, overlaid, overlayOpacity), layer.a) * qt_Opacity;
}
