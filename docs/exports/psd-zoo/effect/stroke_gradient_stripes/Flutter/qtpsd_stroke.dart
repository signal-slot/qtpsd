import 'dart:ui' as ui;

import 'package:flutter/material.dart';

// A Photoshop stroke layer effect (FrFX) drawn natively: the layer outline
// stroked with a colour, a Flutter gradient or a shader (a pattern's
// ImageShader, see qtpsd_pattern.dart). position: 0 outside, 1 inside,
// 2 centre. Put it in a Stack above the layer, filling the layer box; the
// outside part is painted beyond the box (set clipBehavior: Clip.none).
class QtPsdStroke extends StatelessWidget {
  const QtPsdStroke({
    super.key,
    required this.path,
    required this.width,
    required this.position,
    this.color,
    this.gradient,
    this.gradientRect,
    this.shader,
    this.opacity = 1.0,
  });

  final Path path;
  final double width;
  final int position;
  final Color? color;
  final Gradient? gradient;
  final Rect? gradientRect;
  final ui.Shader? shader;
  final double opacity;

  @override
  Widget build(BuildContext context) {
    Widget child = CustomPaint(
      painter: _QtPsdStrokePainter(this),
    );
    if (opacity < 1.0) {
      child = Opacity(opacity: opacity, child: child);
    }
    return IgnorePointer(child: child);
  }
}

class _QtPsdStrokePainter extends CustomPainter {
  _QtPsdStrokePainter(this.stroke);

  final QtPsdStroke stroke;

  @override
  void paint(Canvas canvas, Size size) {
    final paint = Paint()
      ..style = PaintingStyle.stroke
      ..isAntiAlias = true;
    if (stroke.shader != null) {
      paint.shader = stroke.shader;
    } else if (stroke.gradient != null) {
      paint.shader = stroke.gradient!.createShader(stroke.gradientRect ?? (Offset.zero & size));
    } else {
      paint.color = stroke.color ?? const Color(0xFF000000);
    }
    canvas.save();
    switch (stroke.position) {
      case 0:
        canvas.clipPath(Path.combine(
          PathOperation.difference,
          Path()..addRect(const Rect.fromLTWH(-100000, -100000, 200000, 200000)),
          stroke.path,
        ));
        paint.strokeWidth = stroke.width * 2;
        break;
      case 1:
        canvas.clipPath(stroke.path);
        paint.strokeWidth = stroke.width * 2;
        break;
      default:
        paint.strokeWidth = stroke.width;
        break;
    }
    canvas.drawPath(stroke.path, paint);
    canvas.restore();
  }

  @override
  bool shouldRepaint(covariant _QtPsdStrokePainter oldDelegate) => false;
}
