import 'dart:math' as math;
import 'dart:ui' as ui;

import 'package:flutter/material.dart';
import 'package:flutter/rendering.dart';

// Shades its child with Photoshop's Bevel and Emboss layer effect (technique
// Smooth, the part inside the layer) at run time. The child is sampled into an
// image every time it repaints and run through the passes of
// shaders/psd_bevel.frag (list it under `shaders:` in pubspec.yaml); the last
// one paints the bevelled child in place of the child. Nothing is
// pre-rendered, and no height map is an asset.
class PsdBevel extends StatefulWidget {
  const PsdBevel({
    super.key,
    required this.radius,
    this.depth = 1.0,
    this.angle = 120.0,
    this.altitude = 30.0,
    this.highlightColor = const Color(0xFFFFFFFF),
    this.highlightOpacity = 0.75,
    this.highlightMode = 1,
    this.shadowColor = const Color(0xFF000000),
    this.shadowOpacity = 0.75,
    this.shadowMode = 0,
    this.pad = 0.0,
    required this.child,
  });

  /// How far the bevel reaches into the layer, in logical pixels
  final double radius;

  /// Photoshop's depth, 1 for 100 %; negative for the direction Down
  final double depth;

  /// Direction to the light and its height over the canvas, in degrees
  final double angle;
  final double altitude;

  final Color highlightColor;
  final double highlightOpacity;

  /// Blend mode ids of psd_blend.frag, -1 for Normal
  final int highlightMode;
  final Color shadowColor;
  final double shadowOpacity;
  final int shadowMode;

  /// How far the child paints beyond its box, e.g. the stroke of a shape
  final double pad;
  final Widget child;

  @override
  State<PsdBevel> createState() => _PsdBevelState();
}

class _PsdBevelState extends State<PsdBevel> {
  static Future<ui.FragmentProgram>? _loading;

  // MAX_RADIUS of shaders/psd_bevel.frag
  static const double _maxRadius = 250.0;

  ui.FragmentProgram? _program;

  @override
  void initState() {
    super.initState();
    _load();
  }

  Future<void> _load() async {
    final ui.FragmentProgram program;
    try {
      program = await (_loading ??=
          ui.FragmentProgram.fromAsset('shaders/psd_bevel.frag'));
    } catch (e) {
      // Degrade gracefully: the child renders without its bevel
      debugPrint('PsdBevel: failed to load shader: $e');
      return;
    }
    if (mounted) {
      setState(() => _program = program);
    }
  }

  // The field is computed on logical pixels, as Photoshop does on the
  // document's, or coarser where the radius would exceed the shader's largest
  double get _fieldScale =>
      math.min(1.0, _maxRadius / math.max(widget.radius, 1.0));

  // Paints src, the child, over size; low is the child at _fieldScale
  void _paint(ui.Image src, ui.Image low, Size size, Canvas canvas) {
    final scale = _fieldScale;
    final gridW = math.max(1, (size.width * scale).round());
    final gridH = math.max(1, (size.height * scale).round());
    final grid = Size(gridW.toDouble(), gridH.toDouble());
    final angle = widget.angle * math.pi / 180.0;
    final altitude = widget.altitude * math.pi / 180.0;

    List<double> color(Color c, double opacity) => [c.r, c.g, c.b, opacity];

    ui.FragmentShader shader(
        int pass, Size out, ui.Image source, ui.Image gradX, ui.Image gradY) {
      // The float uniform order of shaders/psd_bevel.frag
      final values = [
        out.width,
        out.height,
        grid.width,
        grid.height,
        pass.toDouble(),
        widget.radius * scale,
        widget.depth,
        math.cos(altitude) * math.cos(angle),
        -math.cos(altitude) * math.sin(angle),
        math.sin(altitude),
        ...color(widget.highlightColor, widget.highlightOpacity),
        ...color(widget.shadowColor, widget.shadowOpacity),
        widget.highlightMode.toDouble(),
        widget.shadowMode.toDouble(),
      ];
      final s = _program!.fragmentShader();
      for (var i = 0; i < values.length; ++i) {
        s.setFloat(i, values[i]);
      }
      s.setImageSampler(0, source);
      s.setImageSampler(1, gradX);
      s.setImageSampler(2, gradY);
      return s;
    }

    ui.Image field(int pass, ui.Image source) {
      final s = shader(pass, grid, source, source, source);
      final recorder = ui.PictureRecorder();
      Canvas(recorder).drawRect(
        Offset.zero & grid,
        Paint()
          ..shader = s
          ..blendMode = BlendMode.src,
      );
      final picture = recorder.endRecording();
      final result = picture.toImageSync(gridW, gridH);
      picture.dispose();
      s.dispose();
      return result;
    }

    final tentRow = field(0, low);
    final slopeRow = field(1, low);
    final gradX = field(2, slopeRow);
    final gradY = field(3, tentRow);
    final s = shader(4, size, src, gradX, gradY);
    canvas.drawRect(Offset.zero & size, Paint()..shader = s);
    s.dispose();
    for (final image in [tentRow, slopeRow, gradX, gradY]) {
      image.dispose();
    }
  }

  @override
  Widget build(BuildContext context) {
    if (_program == null) {
      return widget.child;
    }
    // A new closure per build repaints with the current parameters
    return _PsdBevelSampler(
      (src, low, size, canvas) => _paint(src, low, size, canvas),
      _fieldScale,
      widget.pad,
      child: widget.child,
    );
  }
}

typedef _PsdBevelPainter = void Function(
    ui.Image src, ui.Image low, Size size, Canvas canvas);

// Rasterizes its child every time it repaints, at the device pixel ratio and
// at fieldScale, and lets the painter draw the processed result on the canvas
// instead (as psd_camera_raw.dart's _PsdCameraRawSampler).
class _PsdBevelSampler extends SingleChildRenderObjectWidget {
  const _PsdBevelSampler(this.painter, this.fieldScale, this.pad,
      {required Widget child})
      : super(child: child);

  final _PsdBevelPainter painter;
  final double fieldScale;
  final double pad;

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _RenderPsdBevelSampler(painter, fieldScale, pad,
          MediaQuery.maybeOf(context)?.devicePixelRatio ?? 1.0);

  @override
  void updateRenderObject(
      BuildContext context, covariant _RenderPsdBevelSampler renderObject) {
    renderObject
      ..painter = painter
      ..fieldScale = fieldScale
      ..pad = pad
      ..devicePixelRatio = MediaQuery.maybeOf(context)?.devicePixelRatio ?? 1.0
      ..markNeedsPaint();
  }
}

class _RenderPsdBevelSampler extends RenderProxyBox {
  _RenderPsdBevelSampler(
      this.painter, this.fieldScale, this.pad, this.devicePixelRatio);

  _PsdBevelPainter painter;
  double fieldScale;
  double pad;
  double devicePixelRatio;

  @override
  Rect get paintBounds => super.paintBounds.inflate(pad);

  @override
  void paint(PaintingContext context, Offset offset) {
    final child = this.child;
    if (child == null || size.isEmpty) {
      return;
    }
    final bounds = (Offset.zero & size).inflate(pad);
    final images =
        _CaptureContext.capture(child, bounds, [devicePixelRatio, fieldScale]);
    // The painter draws at the origin, where its shader's coordinates start
    final canvas = context.canvas;
    canvas.save();
    canvas.translate(offset.dx + bounds.left, offset.dy + bounds.top);
    try {
      painter(images[0], images[1], bounds.size, canvas);
    } finally {
      canvas.restore();
      for (final image in images) {
        image.dispose();
      }
    }
  }
}

// Paints a render object into images of its own instead of on the canvas, one
// per pixel ratio.
// It is called from paint(), so the result can be drawn on the same canvas as
// everything around it, and a saveLayer opened by an enclosing widget (a group
// with a blend mode, an opacity, a clip or a mask) keeps it. For the same
// reason nothing below may have a compositing layer of its own: it would be
// captured, but could not make this widget repaint. The exporter writes
// PsdLayerEffect instead of Opacity there.
class _CaptureContext extends PaintingContext {
  _CaptureContext(super.containerLayer, super.estimatedBounds);

  static List<ui.Image> capture(
      RenderBox child, Rect bounds, List<double> pixelRatios) {
    final handle = LayerHandle<OffsetLayer>(OffsetLayer());
    final layer = handle.layer!;
    _CaptureContext(layer, bounds)
      ..paintChild(child, Offset.zero)
      ..stopRecordingIfNeeded();
    final images = [
      for (final ratio in pixelRatios)
        layer.toImageSync(bounds, pixelRatio: ratio),
    ];
    handle.layer = null;
    return images;
  }
}
