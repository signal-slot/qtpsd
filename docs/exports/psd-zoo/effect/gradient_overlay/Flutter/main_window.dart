import 'dart:ui' as ui;
import 'package:flutter/material.dart';
import 'package:flutter/rendering.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 200,
      width: 200,
      child: Stack(
        children: [
          Positioned(
            height: 200,
            left: 0,
            top: 0,
            width: 200,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 200,
              width: 200,
            ),
          ),
          Positioned(
            height: 200,
            left: 0,
            top: 0,
            width: 200,
            child: SizedBox(
              height: 200,
              width: 200,
              child: PsdLayerEffect(
                child: Stack(
                  children: [
                    Positioned.fill(
                      child: Image.asset(
                        "assets/images/gradient_overlay_target.png", 
                        fit: BoxFit.contain,
                        height: 200,
                        width: 200,
                      ),
                    ),
                    Positioned.fill(
                      child: PsdLayerEffect(
                        blendMode: BlendMode.srcATop,
                        child: DecoratedBox(
                          decoration: BoxDecoration(
                            gradient: LinearGradient(
                              begin: Alignment(0, 1),
                              colors: [
                                Color.fromARGB(255, 255, 0, 0),
                                Color.fromARGB(255, 253, 0, 2),
                                Color.fromARGB(255, 251, 0, 4),
                                Color.fromARGB(255, 248, 0, 7),
                                Color.fromARGB(255, 246, 0, 9),
                                Color.fromARGB(255, 243, 0, 12),
                                Color.fromARGB(255, 240, 0, 15),
                                Color.fromARGB(255, 237, 0, 18),
                                Color.fromARGB(255, 233, 0, 22),
                                Color.fromARGB(255, 230, 0, 25),
                                Color.fromARGB(255, 227, 0, 28),
                                Color.fromARGB(255, 222, 0, 33),
                                Color.fromARGB(255, 218, 0, 37),
                                Color.fromARGB(255, 214, 0, 41),
                                Color.fromARGB(255, 210, 0, 45),
                                Color.fromARGB(255, 206, 0, 49),
                                Color.fromARGB(255, 202, 0, 53),
                                Color.fromARGB(255, 198, 0, 57),
                                Color.fromARGB(255, 193, 0, 62),
                                Color.fromARGB(255, 189, 0, 66),
                                Color.fromARGB(255, 184, 0, 71),
                                Color.fromARGB(255, 179, 0, 76),
                                Color.fromARGB(255, 175, 0, 80),
                                Color.fromARGB(255, 170, 0, 85),
                                Color.fromARGB(255, 165, 0, 90),
                                Color.fromARGB(255, 160, 0, 95),
                                Color.fromARGB(255, 155, 0, 100),
                                Color.fromARGB(255, 151, 0, 104),
                                Color.fromARGB(255, 146, 0, 109),
                                Color.fromARGB(255, 141, 0, 114),
                                Color.fromARGB(255, 136, 0, 119),
                                Color.fromARGB(255, 131, 0, 124),
                                Color.fromARGB(255, 124, 0, 131),
                                Color.fromARGB(255, 119, 0, 136),
                                Color.fromARGB(255, 114, 0, 141),
                                Color.fromARGB(255, 109, 0, 146),
                                Color.fromARGB(255, 104, 0, 151),
                                Color.fromARGB(255, 100, 0, 155),
                                Color.fromARGB(255, 95, 0, 160),
                                Color.fromARGB(255, 90, 0, 165),
                                Color.fromARGB(255, 85, 0, 170),
                                Color.fromARGB(255, 80, 0, 175),
                                Color.fromARGB(255, 76, 0, 179),
                                Color.fromARGB(255, 71, 0, 184),
                                Color.fromARGB(255, 66, 0, 189),
                                Color.fromARGB(255, 62, 0, 193),
                                Color.fromARGB(255, 57, 0, 198),
                                Color.fromARGB(255, 53, 0, 202),
                                Color.fromARGB(255, 49, 0, 206),
                                Color.fromARGB(255, 45, 0, 210),
                                Color.fromARGB(255, 41, 0, 214),
                                Color.fromARGB(255, 37, 0, 218),
                                Color.fromARGB(255, 33, 0, 222),
                                Color.fromARGB(255, 28, 0, 227),
                                Color.fromARGB(255, 25, 0, 230),
                                Color.fromARGB(255, 22, 0, 233),
                                Color.fromARGB(255, 18, 0, 237),
                                Color.fromARGB(255, 15, 0, 240),
                                Color.fromARGB(255, 12, 0, 243),
                                Color.fromARGB(255, 9, 0, 246),
                                Color.fromARGB(255, 7, 0, 248),
                                Color.fromARGB(255, 4, 0, 251),
                                Color.fromARGB(255, 2, 0, 253),
                                Color.fromARGB(255, 0, 0, 255),
                              ],
                              end: Alignment(0, -1),
                              stops: [
                                0,
                                0.015873,
                                0.031746,
                                0.047619,
                                0.0634921,
                                0.0793651,
                                0.0952381,
                                0.111111,
                                0.126984,
                                0.142857,
                                0.15873,
                                0.174603,
                                0.190476,
                                0.206349,
                                0.222222,
                                0.238095,
                                0.253968,
                                0.269841,
                                0.285714,
                                0.301587,
                                0.31746,
                                0.333333,
                                0.349206,
                                0.365079,
                                0.380952,
                                0.396825,
                                0.412698,
                                0.428571,
                                0.444444,
                                0.460317,
                                0.47619,
                                0.492063,
                                0.507937,
                                0.52381,
                                0.539683,
                                0.555556,
                                0.571429,
                                0.587302,
                                0.603175,
                                0.619048,
                                0.634921,
                                0.650794,
                                0.666667,
                                0.68254,
                                0.698413,
                                0.714286,
                                0.730159,
                                0.746032,
                                0.761905,
                                0.777778,
                                0.793651,
                                0.809524,
                                0.825397,
                                0.84127,
                                0.857143,
                                0.873016,
                                0.888889,
                                0.904762,
                                0.920635,
                                0.936508,
                                0.952381,
                                0.968254,
                                0.984127,
                                1,
                              ],
                            ),
                          ),
                        ),
                      ),
                    ),
                  ],
                ),
              ),
            ),
          ),
        ],
      ),
    );
  }
}

// Paints its child in a layer of its own, composited against the backdrop
// with the Paint's blend mode, opacity, colour filter and image filter. All
// of them act in the one saveLayer, so the child must paint on the canvas
// (no ColorFiltered, ImageFiltered or Opacity inside: their compositing
// layers would escape the saveLayer)
class PsdLayerEffect extends SingleChildRenderObjectWidget {
  const PsdLayerEffect({super.key, this.blendMode = BlendMode.srcOver, this.opacity = 1.0,
      this.colorFilter, this.imageFilter, super.child});

  final BlendMode blendMode;
  final double opacity;
  final ColorFilter? colorFilter;
  final ui.ImageFilter? imageFilter;

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _PsdLayerEffectRender(blendMode, opacity, colorFilter, imageFilter);

  @override
  void updateRenderObject(
      BuildContext context, covariant _PsdLayerEffectRender renderObject) {
    renderObject
      ..blendMode = blendMode
      ..opacity = opacity
      ..colorFilter = colorFilter
      ..imageFilter = imageFilter;
  }
}

class _PsdLayerEffectRender extends RenderProxyBox {
  _PsdLayerEffectRender(this.blendMode, this.opacity, this.colorFilter, this.imageFilter);

  BlendMode blendMode;
  double opacity;
  ColorFilter? colorFilter;
  ui.ImageFilter? imageFilter;

  @override
  void paint(PaintingContext context, Offset offset) {
    if (child == null) return;
    final paint = Paint()
      ..blendMode = blendMode
      ..color = Color.fromRGBO(0, 0, 0, opacity);
    if (colorFilter != null) paint.colorFilter = colorFilter;
    if (imageFilter != null) paint.imageFilter = imageFilter;
    context.canvas.saveLayer(offset & size, paint);
    context.paintChild(child!, offset);
    context.canvas.restore();
  }
}
