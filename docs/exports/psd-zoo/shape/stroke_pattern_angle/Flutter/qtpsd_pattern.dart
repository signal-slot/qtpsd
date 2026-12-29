import 'dart:typed_data';
import 'dart:ui' as ui;

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import 'qtpsd_stroke.dart';

// A Photoshop pattern (a pattern fill, a Pattern Overlay effect or a pattern
// stroke) painted natively: the pattern tile, loaded from its asset, repeated
// by an ImageShader. `matrix` (a column-major 4x4 matrix) maps tile pixels to
// the widget's coordinates; it carries the pattern scale and angle and anchors
// the tiling at the document origin.
//
// Without strokeWidth the pattern fills `path` (the whole box when null).
// With strokeWidth it strokes `path` with QtPsdStroke (strokePosition: 0
// outside, 1 inside, 2 centre). Put it in a Stack filling the layer box.
class QtPsdPattern extends StatefulWidget {
  const QtPsdPattern({
    super.key,
    required this.asset,
    required this.matrix,
    this.path,
    this.strokeWidth,
    this.strokePosition = 2,
    this.opacity = 1.0,
    this.filterQuality = FilterQuality.low,
  });

  final String asset;
  final List<double> matrix;
  final Path? path;
  final double? strokeWidth;
  final int strokePosition;
  final double opacity;
  final FilterQuality filterQuality;

  @override
  State<QtPsdPattern> createState() => _QtPsdPatternState();
}

class _QtPsdPatternState extends State<QtPsdPattern> {
  static final Map<String, Future<ui.Image>> _cache = {};

  ui.Image? _image;

  static Future<ui.Image> _decode(String asset) async {
    final data = await rootBundle.load(asset);
    final codec = await ui.instantiateImageCodec(data.buffer.asUint8List());
    final frame = await codec.getNextFrame();
    return frame.image;
  }

  Future<void> _load() async {
    final asset = widget.asset;
    final ui.Image image;
    try {
      image = await (_cache[asset] ??= _decode(asset));
    } catch (e) {
      // The pattern is left out; the rest of the layer still renders
      debugPrint('QtPsdPattern: failed to load $asset: $e');
      return;
    }
    if (!mounted || widget.asset != asset) {
      return;
    }
    setState(() {
      _image = image;
    });
  }

  @override
  void initState() {
    super.initState();
    _load();
  }

  @override
  void didUpdateWidget(covariant QtPsdPattern oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.asset != widget.asset) {
      _image = null;
      _load();
    }
  }

  @override
  Widget build(BuildContext context) {
    final image = _image;
    if (image == null) {
      return const SizedBox.shrink();
    }
    final shader = ui.ImageShader(
      image,
      ui.TileMode.repeated,
      ui.TileMode.repeated,
      Float64List.fromList(widget.matrix),
      filterQuality: widget.filterQuality,
    );
    final strokeWidth = widget.strokeWidth;
    if (strokeWidth != null && widget.path != null) {
      return QtPsdStroke(
        path: widget.path!,
        width: strokeWidth,
        position: widget.strokePosition,
        shader: shader,
        opacity: widget.opacity,
      );
    }
    return IgnorePointer(
      child: CustomPaint(
        painter: _QtPsdPatternPainter(shader, widget.path, widget.opacity),
      ),
    );
  }
}

class _QtPsdPatternPainter extends CustomPainter {
  _QtPsdPatternPainter(this.shader, this.path, this.opacity);

  final ui.Shader shader;
  final Path? path;
  final double opacity;

  @override
  void paint(Canvas canvas, Size size) {
    final paint = Paint()
      ..shader = shader
      ..isAntiAlias = true
      // With a shader only the colour's alpha is used
      ..color = Color.fromRGBO(0, 0, 0, opacity.clamp(0.0, 1.0));
    if (path != null) {
      canvas.drawPath(path!, paint);
    } else {
      canvas.drawRect(Offset.zero & size, paint);
    }
  }

  @override
  bool shouldRepaint(covariant _QtPsdPatternPainter oldDelegate) =>
      oldDelegate.shader != shader ||
      oldDelegate.path != path ||
      oldDelegate.opacity != opacity;
}
