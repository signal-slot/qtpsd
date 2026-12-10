import 'dart:ui' as ui;
import 'package:flutter/material.dart';
import 'package:flutter/rendering.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 200,
      width: 300,
      child: Stack(
        children: [
          Positioned(
            height: 200,
            left: 0,
            top: 0,
            width: 300,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 200,
              width: 300,
            ),
          ),
          Positioned(
            height: 140,
            left: 10,
            top: 30,
            width: 80,
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned(
                  height: 154,
                  left: -5.5,
                  top: -4.40192,
                  width: 94,
                  child: PsdNativeBlend(
                    blendMode: BlendMode.multiply,
                    child: ImageFiltered(
                      imageFilter: ui.ImageFilter.blur(sigmaX: 1.66667, sigmaY: 1.66667, tileMode: TileMode.decal),
                      child: Padding(
                        padding: EdgeInsets.all(7),
                        child: ColorFiltered(
                          colorFilter: ColorFilter.mode(Color.fromARGB(191, 0, 0, 0), BlendMode.srcIn),
                          child: Image.asset(
                            "assets/images/styled_1.png", 
                            fit: BoxFit.contain,
                            height: 140,
                            width: 80,
                          ),
                        ),
                      ),
                    ),
                  ),
                ),
                Positioned.fill(
                  child: Image.asset(
                    "assets/images/styled_1.png", 
                    fit: BoxFit.contain,
                    height: 140,
                    width: 80,
                  ),
                ),
              ],
            ),
          ),
          Positioned(
            height: 140,
            left: 100,
            top: 30,
            width: 80,
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned(
                  height: 154,
                  left: -5.5,
                  top: -4.40192,
                  width: 94,
                  child: PsdNativeBlend(
                    blendMode: BlendMode.multiply,
                    child: ImageFiltered(
                      imageFilter: ui.ImageFilter.blur(sigmaX: 1.66667, sigmaY: 1.66667, tileMode: TileMode.decal),
                      child: Padding(
                        padding: EdgeInsets.all(7),
                        child: ColorFiltered(
                          colorFilter: ColorFilter.mode(Color.fromARGB(191, 0, 0, 0), BlendMode.srcIn),
                          child: Image.asset(
                            "assets/images/styled_2.png", 
                            fit: BoxFit.contain,
                            height: 140,
                            width: 80,
                          ),
                        ),
                      ),
                    ),
                  ),
                ),
                Positioned.fill(
                  child: Image.asset(
                    "assets/images/styled_2.png", 
                    fit: BoxFit.contain,
                    height: 140,
                    width: 80,
                  ),
                ),
              ],
            ),
          ),
          Positioned(
            height: 140,
            left: 190,
            top: 30,
            width: 80,
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned(
                  height: 154,
                  left: -5.5,
                  top: -4.40192,
                  width: 94,
                  child: PsdNativeBlend(
                    blendMode: BlendMode.multiply,
                    child: ImageFiltered(
                      imageFilter: ui.ImageFilter.blur(sigmaX: 1.66667, sigmaY: 1.66667, tileMode: TileMode.decal),
                      child: Padding(
                        padding: EdgeInsets.all(7),
                        child: ColorFiltered(
                          colorFilter: ColorFilter.mode(Color.fromARGB(191, 0, 0, 0), BlendMode.srcIn),
                          child: Image.asset(
                            "assets/images/styled_3.png", 
                            fit: BoxFit.contain,
                            height: 140,
                            width: 80,
                          ),
                        ),
                      ),
                    ),
                  ),
                ),
                Positioned.fill(
                  child: Image.asset(
                    "assets/images/styled_3.png", 
                    fit: BoxFit.contain,
                    height: 140,
                    width: 80,
                  ),
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }
}

// Composites its child against the backdrop with a Photoshop blend mode
class PsdNativeBlend extends SingleChildRenderObjectWidget {
  const PsdNativeBlend({super.key, required this.blendMode, this.opacity = 1.0, super.child});

  final BlendMode blendMode;
  final double opacity;

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _PsdNativeBlendRender(blendMode, opacity);

  @override
  void updateRenderObject(
      BuildContext context, covariant _PsdNativeBlendRender renderObject) {
    renderObject.blendMode = blendMode;
    renderObject.opacity = opacity;
  }
}

class _PsdNativeBlendRender extends RenderProxyBox {
  _PsdNativeBlendRender(this._blendMode, this._opacity);

  double _opacity;
  set opacity(double value) {
    if (value == _opacity) return;
    _opacity = value;
    markNeedsPaint();
  }

  BlendMode _blendMode;
  set blendMode(BlendMode value) {
    if (value == _blendMode) return;
    _blendMode = value;
    markNeedsPaint();
  }

  @override
  void paint(PaintingContext context, Offset offset) {
    if (child == null) return;
    context.canvas
        .saveLayer(offset & size, Paint()
          ..blendMode = _blendMode
          ..color = Color.fromRGBO(0, 0, 0, _opacity));
    context.paintChild(child!, offset);
    context.canvas.restore();
  }
}
