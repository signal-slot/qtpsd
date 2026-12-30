// Composites a foreground widget over a background widget with a Photoshop
// blend mode. Both subtrees are rasterized into textures and run through the
// psd_blend.frag fragment shader. Mode ids (0..24) match the QtQuick
// blend.frag: 0 multiply, 1 screen, 2 overlay, 3 darken, 4 lighten,
// 5 color dodge, 6 color burn, 7 hard light, 8 soft light, 9 difference,
// 10 exclusion, 11 linear burn, 12 linear dodge, 13 vivid light,
// 14 linear light, 15 pin light, 16 hard mix, 17 subtract, 18 divide,
// 19 darker color, 20 lighter color, 21 hue, 22 saturation, 23 color,
// 24 luminosity, 25 dissolve.

import 'dart:ui' as ui;

import 'package:flutter/material.dart';
import 'package:flutter/rendering.dart';

class PsdBlend extends StatefulWidget {
  const PsdBlend({
    super.key,
    required this.mode,
    required this.background,
    required this.foreground,
  });

  final int mode;
  final Widget background;
  final Widget foreground;

  @override
  State<PsdBlend> createState() => _PsdBlendState();
}

// Images shared by the two capture widgets of one PsdBlend. The background is
// captured first (it comes first in paint order) and the foreground composites
// both. Neither is a repaint boundary, so they always paint together and the
// result never lags a frame behind.
class _Captured {
  ui.Image? bg;
  final List<ui.Image> _previous = [];

  void setBackground(ui.Image image) {
    bg?.dispose();
    bg = image;
  }

  // Images of the last composite stay alive until the next one replaces
  // them: the scene may still be rasterizing from them.
  void keep(List<ui.Image> images) {
    for (final image in _previous) {
      image.dispose();
    }
    _previous
      ..clear()
      ..addAll(images);
  }

  void dispose() {
    bg?.dispose();
    bg = null;
    keep(const []);
  }
}

class _PsdBlendState extends State<PsdBlend> {
  static ui.FragmentProgram? _program;

  ui.FragmentShader? _shader;
  final _Captured _captured = _Captured();

  @override
  void initState() {
    super.initState();
    _load();
  }

  @override
  void dispose() {
    _captured.dispose();
    _shader?.dispose();
    super.dispose();
  }

  Future<void> _load() async {
    final ui.FragmentShader shader;
    try {
      _program ??= await ui.FragmentProgram.fromAsset('shaders/psd_blend.frag');
      shader = _program!.fragmentShader();
    } catch (e) {
      // Degrade gracefully: the foreground renders with normal blending
      debugPrint('PsdBlend: failed to load shader: $e');
      return;
    }
    if (!mounted) {
      shader.dispose();
      return;
    }
    setState(() => _shader = shader);
  }

  @override
  Widget build(BuildContext context) {
    final shader = _shader;
    if (shader == null) {
      return Stack(
        fit: StackFit.passthrough,
        children: [widget.background, widget.foreground],
      );
    }
    // Paint order: capture the background, then capture the foreground and
    // draw the blended result in its place.
    return Stack(
      fit: StackFit.passthrough,
      children: [
        _PsdCapture(_captured, null, widget.mode, child: widget.background),
        _PsdCapture(_captured, shader, widget.mode, child: widget.foreground),
      ],
    );
  }
}

// Rasterizes its child into a ui.Image on every paint instead of painting it.
// The background instance (shader == null) only stores the image; the
// foreground instance blends its image over the stored background and
// paints the result.
class _PsdCapture extends SingleChildRenderObjectWidget {
  const _PsdCapture(this.captured, this.shader, this.mode,
      {required Widget child})
      : super(child: child);

  final _Captured captured;
  final ui.FragmentShader? shader;
  final int mode;

  @override
  RenderObject createRenderObject(BuildContext context) => _RenderPsdCapture(
      captured,
      shader,
      mode,
      MediaQuery.maybeOf(context)?.devicePixelRatio ?? 1.0);

  @override
  void updateRenderObject(
      BuildContext context, covariant _RenderPsdCapture renderObject) {
    renderObject
      ..captured = captured
      ..shader = shader
      ..mode = mode
      ..devicePixelRatio = MediaQuery.maybeOf(context)?.devicePixelRatio ?? 1.0;
  }
}

class _RenderPsdCapture extends RenderProxyBox {
  _RenderPsdCapture(
      this._captured, this._shader, this._mode, this._devicePixelRatio);

  _Captured _captured;
  set captured(_Captured value) {
    if (identical(value, _captured)) {
      return;
    }
    _captured = value;
    markNeedsPaint();
  }

  ui.FragmentShader? _shader;
  set shader(ui.FragmentShader? value) {
    if (identical(value, _shader)) {
      return;
    }
    _shader = value;
    markNeedsPaint();
  }

  int _mode;
  set mode(int value) {
    if (value == _mode) {
      return;
    }
    _mode = value;
    markNeedsPaint();
  }

  double _devicePixelRatio;
  set devicePixelRatio(double value) {
    if (value == _devicePixelRatio) {
      return;
    }
    _devicePixelRatio = value;
    markNeedsPaint();
  }

  @override
  void paint(PaintingContext context, Offset offset) {
    final child = this.child;
    if (child == null || size.isEmpty) {
      return;
    }
    // Device pixels, so the textures match what would have been painted.
    final width = (_devicePixelRatio * size.width).ceil();
    final height = (_devicePixelRatio * size.height).ceil();
    final image = _CaptureContext.capture(child, size, _devicePixelRatio);

    final shader = _shader;
    final mode = _mode;
    if (shader == null) {
      _captured.setBackground(image);
      return;
    }
    final bg = _captured.bg;
    if (bg == null) {
      image.dispose();
      return;
    }

    // Run the shader offscreen with an identity transform, so that
    // FlutterFragCoord() is the texel position in both textures whatever
    // the transform of the canvas is.
    shader
      ..setFloat(0, width.toDouble())
      ..setFloat(1, height.toDouble())
      ..setFloat(2, mode.toDouble())
      ..setImageSampler(0, bg)
      ..setImageSampler(1, image);
    final blendRecorder = ui.PictureRecorder();
    Canvas(blendRecorder).drawRect(
        Rect.fromLTWH(0, 0, width.toDouble(), height.toDouble()),
        Paint()..shader = shader);
    final blendPicture = blendRecorder.endRecording();
    final blended = blendPicture.toImageSync(width, height);
    blendPicture.dispose();
    _captured.keep([image, blended]);

    // Draw the blended pixels back at logical size in place of the children.
    context.canvas.drawImageRect(
        blended,
        Rect.fromLTWH(0, 0, width.toDouble(), height.toDouble()),
        offset & Size(width / _devicePixelRatio, height / _devicePixelRatio),
        Paint()..filterQuality = FilterQuality.none);
  }
}

// Paints a render object into an image of its own instead of on the canvas.
// It is called from paint(), so the result can be drawn on the same canvas as
// everything around it, and a saveLayer opened by an enclosing widget (a group
// with a blend mode, an opacity, a clip or a mask) keeps it. A repaint
// boundary with a layer of its own would end that canvas and escape the
// saveLayer. For the same reason nothing below may be a repaint boundary: it
// would be captured, but could not make this widget repaint. The exporter
// writes PsdLayerEffect instead of Opacity there.
class _CaptureContext extends PaintingContext {
  _CaptureContext(super.containerLayer, super.estimatedBounds);

  static ui.Image capture(RenderBox child, Size size, double pixelRatio) {
    final handle = LayerHandle<OffsetLayer>(OffsetLayer());
    final layer = handle.layer!;
    final bounds = Offset.zero & size;
    _CaptureContext(layer, bounds)
      ..paintChild(child, Offset.zero)
      ..stopRecordingIfNeeded();
    final image = layer.toImageSync(bounds, pixelRatio: pixelRatio);
    handle.layer = null;
    return image;
  }
}
