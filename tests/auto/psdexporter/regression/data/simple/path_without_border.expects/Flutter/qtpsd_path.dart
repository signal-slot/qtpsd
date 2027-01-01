import 'dart:ui' show ImageFilter;

import 'package:flutter/material.dart';

class QtPsdPathBorder extends ShapeBorder {
  const QtPsdPathBorder({required this.path, this.color = null, this.width = 1.0, this.spread = 0.0, this.blur = 0.0});

  final Path path;
  final Color? color;
  final double width;

  // Only for a decoration that paints nothing but a shadow: the outline grown
  // by spread on every side, then blurred with this blur radius. The BoxShadow
  // has no spreadRadius, as that only resizes the rect, not the path.
  final double spread;
  final double blur;
  
  @override
  EdgeInsetsGeometry get dimensions => EdgeInsets.all(width);
  
  @override
  Path getInnerPath(Rect rect, {TextDirection? textDirection}) {
    return getOuterPath(rect, textDirection: textDirection);
  }
  
  @override
  Path getOuterPath(Rect rect, {TextDirection? textDirection}) {
    return path;
  }
  
  @override
  bool get preferPaintInterior => true;

  @override 
  void paintInterior(Canvas canvas, Rect rect, Paint paint, {TextDirection? textDirection}) {
    final outline = path.shift(Offset(rect.left, rect.top));
    if (spread <= 0) {
      canvas.drawPath(outline, paint);
      return;
    }
    // Flutter cannot offset a path: the fill plus a round stroke twice as wide
    // as the spread covers the grown outline. Both are drawn opaque into one
    // layer, which takes the shadow's opacity and blur, so that their overlap
    // is not composited twice. The mask filter is null when the BoxShadow's
    // blur is off (debugDisableShadows).
    final layer = Paint()..color = paint.color;
    if (blur > 0 && paint.maskFilter != null) {
      final sigma = Shadow.convertRadiusToSigma(blur);
      layer.imageFilter = ImageFilter.blur(sigmaX: sigma, sigmaY: sigma, tileMode: TileMode.decal);
    }
    final solid = Paint()..color = paint.color.withAlpha(255);
    canvas.saveLayer(null, layer);
    canvas.drawPath(outline, solid);
    solid
      ..style = PaintingStyle.stroke
      ..strokeWidth = 2 * spread
      ..strokeCap = StrokeCap.round
      ..strokeJoin = StrokeJoin.round;
    // A contour may end on its start without close(), which would leave a
    // notch there: stroke each one closed, its round caps making the join
    for (final contour in outline.computeMetrics(forceClosed: true)) {
      canvas.drawPath(contour.extractPath(0, contour.length), solid);
    }
    canvas.restore();
  }

  @override
  void paint(Canvas canvas, Rect rect, {TextDirection? textDirection}) {
    if (color != null) {
      final paint = Paint()
        ..color = color!
        ..strokeWidth = width
        ..style = PaintingStyle.stroke;
      canvas.drawPath(path.shift(Offset(rect.left, rect.top)), paint);
    }
  }
  
  @override
  ShapeBorder scale(double t) {
    //TODO
    return this;
  }
}
