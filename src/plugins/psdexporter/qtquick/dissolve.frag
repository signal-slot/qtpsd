#version 440

// Dissolve blend mode as the last layer.effect of a layer's item. Photoshop
// shows each pixel of a Dissolve layer either fully opaque or not at all: a
// pixel stays when a per-pixel random threshold lies below its alpha times
// the layer opacity. Photoshop's noise pattern is its own; this uses a
// deterministic hash of the texel position in the layer, so the share of
// opaque pixels matches while the pattern differs. The exporter
// (QPsdQmlExporterPlugin::applyDissolve) passes the layer's opacity as
// dissolveOpacity and takes it off the item, so qt_Opacity only carries the
// opacity of the item's ancestors, which composite normally.
// The colour of a kept pixel is the layer colour, unpremultiplied.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float dissolveOpacity; // the layer's opacity (opacity times fill)
    float texW;            // texel size of 'source'
    float texH;
};

layout(binding = 1) uniform sampler2D source; // the layer (premultiplied)

// Hash of an integer texel position to [0, 1) (Dave Hoskins, "Hash without
// Sine", MIT), float-only so that it runs on GLSL ES 1.00 too
float hash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

void main()
{
    vec4 layer = texture(source, qt_TexCoord0);
    float alpha = layer.a * dissolveOpacity;
    vec2 texel = floor(qt_TexCoord0 * vec2(texW, texH));
    if (layer.a <= 0.0 || hash12(texel) >= alpha) {
        fragColor = vec4(0.0);
        return;
    }
    fragColor = vec4(layer.rgb / layer.a, 1.0) * qt_Opacity;
}
