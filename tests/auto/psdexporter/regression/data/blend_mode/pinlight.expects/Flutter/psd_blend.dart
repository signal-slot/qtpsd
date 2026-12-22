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

// Images shared by the two capture layers of one PsdBlend. The background is
// captured first (it comes first in paint order) and the foreground layer
// composites both in the same frame, so the result never lags a frame behind
// and needs no extra repaint.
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

// Rasterizes its child into a ui.Image on every frame instead of painting it.
// The background instance (shader == null) only stores the image; the
// foreground instance blends its image over the stored background and adds
// the result to the scene.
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
    markNeedsCompositedLayerUpdate();
  }

  ui.FragmentShader? _shader;
  set shader(ui.FragmentShader? value) {
    if (identical(value, _shader)) {
      return;
    }
    _shader = value;
    markNeedsCompositedLayerUpdate();
  }

  int _mode;
  set mode(int value) {
    if (value == _mode) {
      return;
    }
    _mode = value;
    markNeedsCompositedLayerUpdate();
  }

  double _devicePixelRatio;
  set devicePixelRatio(double value) {
    if (value == _devicePixelRatio) {
      return;
    }
    _devicePixelRatio = value;
    markNeedsCompositedLayerUpdate();
  }

  @override
  bool get alwaysNeedsCompositing => true;

  @override
  bool get isRepaintBoundary => true;

  @override
  OffsetLayer updateCompositedLayer(
      {required covariant _PsdCaptureLayer? oldLayer}) {
    final layer = oldLayer ?? _PsdCaptureLayer();
    layer
      ..captured = _captured
      ..shader = _shader
      ..mode = _mode
      ..size = size
      ..devicePixelRatio = _devicePixelRatio;
    return layer;
  }
}

class _PsdCaptureLayer extends OffsetLayer {
  late _Captured captured;
  ui.FragmentShader? shader;
  int mode = -1;
  Size size = Size.zero;
  double devicePixelRatio = 1.0;

  @override
  void addToScene(ui.SceneBuilder builder) {
    if (size.isEmpty) {
      return;
    }
    // Device pixels, so the textures match what would have been painted.
    final width = (devicePixelRatio * size.width).ceil();
    final height = (devicePixelRatio * size.height).ceil();

    // The children are positioned relative to this layer (no offset here).
    final sceneBuilder = ui.SceneBuilder();
    sceneBuilder.pushTransform(
        Matrix4.diagonal3Values(devicePixelRatio, devicePixelRatio, 1).storage);
    addChildrenToScene(sceneBuilder);
    sceneBuilder.pop();
    final scene = sceneBuilder.build();
    final image = scene.toImageSync(width, height);
    scene.dispose();

    final shader = this.shader;
    if (shader == null) {
      captured.setBackground(image);
      return;
    }
    final bg = captured.bg;
    if (bg == null) {
      image.dispose();
      return;
    }

    // Run the shader offscreen with an identity transform, so that
    // FlutterFragCoord() is the texel position in both textures whatever
    // the transform of this layer on screen is.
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
    captured.keep([image, blended]);

    // Draw the blended pixels back at logical size in place of the children.
    final recorder = ui.PictureRecorder();
    Canvas(recorder).drawImageRect(
        blended,
        Rect.fromLTWH(0, 0, width.toDouble(), height.toDouble()),
        Rect.fromLTWH(0, 0, width / devicePixelRatio, height / devicePixelRatio),
        Paint()..filterQuality = FilterQuality.none);
    final picture = recorder.endRecording();
    builder.pushOffset(offset.dx, offset.dy);
    builder.addPicture(Offset.zero, picture);
    builder.pop();
    picture.dispose();
  }
}
