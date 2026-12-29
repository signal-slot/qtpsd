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
              child: Stack(
                clipBehavior: Clip.none,
                children: [
                  Positioned(
                    height: 264,
                    left: -32,
                    top: -32,
                    width: 264,
                    child: PsdLayerEffect(
                      child: Stack(
                        children: [
                          SizedBox(
                            height: 264,
                            width: 264,
                          ),
                          Positioned(
                            height: 200,
                            left: 32,
                            top: 32,
                            width: 200,
                            child: Image.asset(
                              "assets/images/satin.png", 
                              fit: BoxFit.contain,
                              height: 200,
                              width: 200,
                            ),
                          ),
                          Positioned.fill(
                            child: PsdLayerEffect(
                              blendMode: BlendMode.multiply,
                              opacity: 0.5,
                              child: PsdLayerEffect(
                                colorFilter: ColorFilter.mode(Color.fromARGB(255, 0, 0, 0), BlendMode.srcIn),
                                child: Stack(
                                  children: [
                                    Container(
                                      color: Colors.white,
                                      height: 264,
                                      width: 264,
                                    ),
                                    Positioned.fill(
                                      child: PsdLayerEffect(
                                        blendMode: BlendMode.dstOut,
                                        child: PsdLayerEffect(
                                          imageFilter: ui.ImageFilter.blur(sigmaX: 6.1101, sigmaY: 6.1101, tileMode: TileMode.decal),
                                          child: Stack(
                                            children: [
                                              SizedBox(
                                                height: 264,
                                                width: 264,
                                              ),
                                              Positioned(
                                                height: 200,
                                                left: 42.4007,
                                                top: 28.4188,
                                                width: 200,
                                                child: Image.asset(
                                                  "assets/images/satin.png", 
                                                  fit: BoxFit.contain,
                                                  height: 200,
                                                  width: 200,
                                                ),
                                              ),
                                              Positioned(
                                                height: 200,
                                                left: 21.5993,
                                                top: 35.5812,
                                                width: 200,
                                                child: PsdLayerEffect(
                                                  blendMode: BlendMode.xor,
                                                  child: Image.asset(
                                                    "assets/images/satin.png", 
                                                    fit: BoxFit.contain,
                                                    height: 200,
                                                    width: 200,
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
                              ),
                            ),
                          ),
                          Positioned(
                            height: 200,
                            left: 32,
                            top: 32,
                            width: 200,
                            child: PsdLayerEffect(
                              blendMode: BlendMode.dstIn,
                              child: Image.asset(
                                "assets/images/satin.png", 
                                fit: BoxFit.contain,
                                height: 200,
                                width: 200,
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
