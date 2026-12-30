#version 460 core

// Photoshop diamond gradient fill (GdFl Type Dmnd) for Flutter
// (FragmentProgram), painted by PsdDiamondGradient (psd_diamond.dart). Port of
// the QtQuick exporter's diamond.frag: the geometry is the one qtpsd decodes
// (QPsdShapeLayerItem::fillGradient()), and 'lut' is the gradient's
// colour/opacity ramp as an uLutSize x 1 image (reverse and the interpolation
// method already applied), read at its texel centres.
// Photoshop samples the diamond at integer pixel coordinates: (x, y) is
// turned about the centre by the angle and t = (|rx| + |ry|) / extent.
//
// The float uniform order must match _PsdDiamondPainter.paint().

#include <flutter/runtime_effect.glsl>

precision highp float;

uniform vec2 uScale;    // logical pixels per document pixel
uniform vec2 uCenter;   // gradient centre in document pixels from the layer's top left
uniform vec2 uRotation; // cosine and sine of the gradient angle
uniform float uExtent;  // L1 distance from position 0 to 1, in document pixels
uniform float uLutSize; // texels of 'lut'
uniform float uDither;  // 1: Photoshop's Dither option

uniform sampler2D lut;

out vec4 fragColor;

void main() {
  vec2 doc = FlutterFragCoord().xy / uScale;
  // Pixel (i, j) of the layer is sampled at (i, j), not at its centre
  vec2 d = doc - 0.5 - uCenter;
  float rx = d.x * uRotation.x - d.y * uRotation.y;
  float ry = d.x * uRotation.y + d.y * uRotation.x;
  float t = clamp((abs(rx) + abs(ry)) / max(uExtent, 1e-6), 0.0, 1.0);
  float index = floor(t * (uLutSize - 1.0) + 0.5);
  vec4 color = texture(lut, vec2((index + 0.5) / uLutSize, 0.5)); // premultiplied
  if (uDither > 0.5) {
    // Up to half an 8-bit level of noise, as dithering breaks up banding
    float n = fract(sin(dot(floor(doc), vec2(12.9898, 78.233))) * 43758.5453);
    color.rgb = clamp(color.rgb + (n - 0.5) / 255.0 * color.a, 0.0, color.a);
  }
  fragColor = color;
}
