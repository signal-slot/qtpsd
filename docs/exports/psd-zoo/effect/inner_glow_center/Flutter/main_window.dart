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
            height: 160,
            left: 20,
            top: 20,
            width: 160,
            child: SizedBox(
              height: 160,
              width: 160,
              child: Stack(
                clipBehavior: Clip.none,
                children: [
                  Positioned(
                    height: 238,
                    left: -39,
                    top: -39,
                    width: 238,
                    child: PsdLayerEffect(
                      child: Stack(
                        children: [
                          SizedBox(
                            height: 238,
                            width: 238,
                          ),
                          Positioned(
                            height: 160,
                            left: 39,
                            top: 39,
                            width: 160,
                            child: Image.asset(
                              "assets/images/inner_glow_center.png", 
                              fit: BoxFit.contain,
                              height: 160,
                              width: 160,
                            ),
                          ),
                          Positioned.fill(
                            child: PsdLayerEffect(
                              blendMode: BlendMode.screen,
                              opacity: 0.8,
                              child: PsdLayerEffect(
                                colorFilter: ColorFilter.mode(Color.fromARGB(255, 255, 255, 200), BlendMode.srcIn),
                                child: PsdLayerEffect(
                                  imageFilter: ui.ImageFilter.blur(sigmaX: 12.3, sigmaY: 12.3, tileMode: TileMode.decal),
                                  child: Stack(
                                    children: [
                                      SizedBox(
                                        height: 238,
                                        width: 238,
                                      ),
                                      Positioned(
                                        height: 160,
                                        left: 39,
                                        top: 39,
                                        width: 160,
                                        child: Image.asset(
                                          "assets/images/inner_glow_center.png", 
                                          fit: BoxFit.contain,
                                          height: 160,
                                          width: 160,
                                        ),
                                      ),
                                    ],
                                  ),
                                ),
                              ),
                            ),
                          ),
                          Positioned(
                            height: 160,
                            left: 39,
                            top: 39,
                            width: 160,
                            child: PsdLayerEffect(
                              blendMode: BlendMode.dstIn,
                              child: Image.asset(
                                "assets/images/inner_glow_center.png", 
                                fit: BoxFit.contain,
                                height: 160,
                                width: 160,
                              ),
                            ),
                          ),
                        ],
                      ),
                    ),
                  ),
                ],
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
