#version 440

// Fragment stage of the text warp effect (see textwarp.vert): the layer
// texture as it is. The uniform block is the one of the vertex stage.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float hDistortion;
    vec2 reach;
    vec4 box;
    vec4 sourceRect;
    vec4 row0ab;
    vec4 row0cd;
    vec4 row1ab;
    vec4 row1cd;
    vec4 row2ab;
    vec4 row2cd;
    vec4 row3ab;
    vec4 row3cd;
};

layout(binding = 1) uniform sampler2D source; // the text (premultiplied)

void main()
{
    fragColor = texture(source, qt_TexCoord0) * qt_Opacity;
}
