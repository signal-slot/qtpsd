#version 440

// Photoshop's Warp Text as the first layer.effect of a text layer's item:
// the vertex stage of a GridMesh moves every vertex of the layer texture
// (the live Text, rendered unwarped) where the warp puts it. The exporter
// (QPsdQmlExporterPlugin::applyTextWarp) passes the geometry QPsdTextWarp
// decoded: the box the warp maps, the horizontal distortion and the 4 x 4
// control points of the bicubic Bezier patch, all in the coordinates of
// the text item, in pixels.
//
// Qt Quick gives the effect item the geometry of the text item, not of its
// layer.sourceRect: the mesh spans the item while the texture spans the
// sourceRect. 'sourceRect' is that rectangle, so the place of a vertex in the
// unwarped text is sourceRect.xy + texture coordinate * sourceRect.zw.
//
// With (u, v) the position of the vertex in the box (0,0 top left, 1,1
// bottom right) and B0..B3 the cubic Bernstein polynomials:
//   v' = 0.5 + (v - 0.5) * (1 + h * (2u - 1))
//   position = sum over i, j of Bi(u) * Bj(v') * P(i, j)
// A vertex outside the box (the margin of the sourceRect) follows the same
// polynomials continued; (u, v) is limited to the box grown by 'reach' so
// that far vertices, which carry no ink, stay near the text.

layout(location = 0) in vec4 qt_Vertex;
layout(location = 1) in vec2 qt_MultiTexCoord0;
layout(location = 0) out vec2 qt_TexCoord0;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float hDistortion; // horizontal distortion / 100
    vec2 reach;        // how far outside the box (u, v) may go
    vec4 box;          // x, y, width, height of the warped box
    vec4 sourceRect;   // x, y, width, height of layer.sourceRect
    // The control points, two per vector (x0, y0, x1, y1): rowAB holds
    // columns 0 and 1, rowCD columns 2 and 3 of a row, rows top to bottom
    vec4 row0ab;
    vec4 row0cd;
    vec4 row1ab;
    vec4 row1cd;
    vec4 row2ab;
    vec4 row2cd;
    vec4 row3ab;
    vec4 row3cd;
};

vec4 bernstein(float t)
{
    float s = 1.0 - t;
    return vec4(s * s * s, 3.0 * s * s * t, 3.0 * s * t * t, t * t * t);
}

vec2 rowPoint(vec4 ab, vec4 cd, vec4 b)
{
    return b.x * ab.xy + b.y * ab.zw + b.z * cd.xy + b.w * cd.zw;
}

void main()
{
    qt_TexCoord0 = qt_MultiTexCoord0;
    vec2 place = sourceRect.xy + qt_MultiTexCoord0 * sourceRect.zw;
    vec2 uv = (place - box.xy) / box.zw;
    uv = clamp(uv, -reach, vec2(1.0) + reach);
    float v = 0.5 + (uv.y - 0.5) * (1.0 + hDistortion * (2.0 * uv.x - 1.0));
    vec4 bu = bernstein(uv.x);
    vec4 bv = bernstein(v);
    vec2 pos = bv.x * rowPoint(row0ab, row0cd, bu)
             + bv.y * rowPoint(row1ab, row1cd, bu)
             + bv.z * rowPoint(row2ab, row2cd, bu)
             + bv.w * rowPoint(row3ab, row3cd, bu);
    gl_Position = qt_Matrix * vec4(pos, 0.0, 1.0);
}
