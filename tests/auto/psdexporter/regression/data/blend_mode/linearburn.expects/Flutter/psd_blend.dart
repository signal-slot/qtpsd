// Composites a foreground widget over a background widget with a Photoshop
// blend mode. Both subtrees are rasterized into textures and run through the
// psd_blend.frag fragment shader. Mode ids (0..24) match the QtQuick
// blend.frag: 0 multiply, 1 screen, 2 overlay, 3 darken, 4 lighten,
// 5 color dodge, 6 color burn, 7 hard light, 8 soft light, 9 difference,
// 10 exclusion, 11 linear burn, 12 linear dodge, 13 vivid light,
// 14 linear light, 15 pin light, 16 hard mix, 17 subtract, 18 divide,
// 19 darker color, 20 lighter color, 21 hue, 22 saturation, 23 color,
// 24 luminosity.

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

class _Captured {
  ui.Image? bg;
  ui.Image? fg;

  void set(bool isBg, ui.Image image) {
    if (isBg) {
      bg?.dispose();
      bg = image;
    } else {
      fg?.dispose();
      fg = image;
    }
  }

  void dispose() {
    bg?.dispose();
    fg?.dispose();
    bg = null;
    fg = null;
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
    // Paint order: capture background, capture foreground, draw the shader.
    return Stack(
      fit: StackFit.passthrough,
      children: [
        _PsdCapture((image) => _captured.set(true, image), child: widget.background),
        _PsdCapture((image) => _captured.set(false, image), child: widget.foreground),
        Positioned.fill(
          child: _PsdBlendDraw(
            shader: shader,
            mode: widget.mode,
            captured: _captured,
          ),
        ),
      ],
    );
  }
}

typedef _CaptureCallback = void Function(ui.Image image);

// Rasterizes its child into a ui.Image on every repaint and hands it to the
// callback without painting the child itself.
class _PsdCapture extends SingleChildRenderObjectWidget {
  const _PsdCapture(this.onCapture, {required Widget child})
      : super(child: child);

  final _CaptureCallback onCapture;

  @override
  RenderObject createRenderObject(BuildContext context) => _RenderPsdCapture(
      onCapture, MediaQuery.maybeOf(context)?.devicePixelRatio ?? 1.0);

  @override
  void updateRenderObject(
      BuildContext context, covariant _RenderPsdCapture renderObject) {
    renderObject
      ..onCapture = onCapture
      ..devicePixelRatio = MediaQuery.maybeOf(context)?.devicePixelRatio ?? 1.0;
  }
}

class _RenderPsdCapture extends RenderProxyBox {
  _RenderPsdCapture(this._onCapture, this._devicePixelRatio);

  _CaptureCallback _onCapture;
  set onCapture(_CaptureCallback value) {
    _onCapture = value;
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
    final layer = oldLayer ?? _PsdCaptureLayer(_onCapture);
    layer
      ..callback = _onCapture
      ..size = size
      ..devicePixelRatio = _devicePixelRatio;
    return layer;
  }
}

class _PsdCaptureLayer extends OffsetLayer {
  _PsdCaptureLayer(this.callback);

  _CaptureCallback callback;
  Size size = Size.zero;
  double devicePixelRatio = 1.0;

  @override
  void addToScene(ui.SceneBuilder builder) {
    if (size.isEmpty) {
      return;
    }
    final sceneBuilder = ui.SceneBuilder();
    sceneBuilder.pushTransform(
        Matrix4.diagonal3Values(devicePixelRatio, devicePixelRatio, 1).storage);
    addChildrenToScene(sceneBuilder);
    sceneBuilder.pop();
    final image = sceneBuilder.build().toImageSync(
          (devicePixelRatio * size.width).ceil(),
          (devicePixelRatio * size.height).ceil(),
        );
    callback(image);
    // Intentionally nothing is added to builder: the draw widget composites.
  }
}

class _PsdBlendDraw extends LeafRenderObjectWidget {
  const _PsdBlendDraw({
    required this.shader,
    required this.mode,
    required this.captured,
  });

  final ui.FragmentShader shader;
  final int mode;
  final _Captured captured;

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _RenderPsdBlendDraw(shader, mode, captured);

  @override
  void updateRenderObject(
      BuildContext context, covariant _RenderPsdBlendDraw renderObject) {
    renderObject
      ..shader = shader
      ..mode = mode
      ..captured = captured;
  }
}

class _RenderPsdBlendDraw extends RenderBox {
  _RenderPsdBlendDraw(this._shader, this._mode, this._captured);

  ui.FragmentShader _shader;
  set shader(ui.FragmentShader v) {
    _shader = v;
    markNeedsPaint();
  }

  int _mode;
  set mode(int v) {
    _mode = v;
    markNeedsPaint();
  }

  _Captured _captured;
  set captured(_Captured v) {
    _captured = v;
    markNeedsPaint();
  }

  @override
  bool get sizedByParent => true;

  @override
  Size computeDryLayout(BoxConstraints constraints) => constraints.biggest;

  @override
  bool hitTestSelf(Offset position) => false;

  @override
  void paint(PaintingContext context, Offset offset) {
    final bg = _captured.bg;
    final fg = _captured.fg;
    if (bg == null || fg == null) {
      return;
    }
    _shader
      ..setFloat(0, size.width)
      ..setFloat(1, size.height)
      ..setFloat(2, _mode.toDouble())
      ..setImageSampler(0, bg)
      ..setImageSampler(1, fg);
    context.canvas.drawRect(offset & size, Paint()..shader = _shader);
  }
}
