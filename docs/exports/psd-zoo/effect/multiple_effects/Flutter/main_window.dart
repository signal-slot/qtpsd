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
            height: 100,
            left: 50,
            top: 50,
            width: 200,
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned.fill(
                  child: Stack(
                    clipBehavior: Clip.none,
                    children: [
                      Positioned(
                        height: 114,
                        left: -4.5,
                        top: -2.66987,
                        width: 214,
                        child: PsdNativeBlend(
                          blendMode: BlendMode.multiply,
                          child: ImageFiltered(
                            imageFilter: ui.ImageFilter.blur(sigmaX: 1.66667, sigmaY: 1.66667, tileMode: TileMode.decal),
                            child: Padding(
                              padding: EdgeInsets.all(7),
                              child: ColorFiltered(
                                colorFilter: ColorFilter.mode(Color.fromARGB(191, 0, 0, 0), BlendMode.srcIn),
                                child: Image.asset(
                                  "assets/images/multi_effect.png", 
                                  fit: BoxFit.contain,
                                  height: 100,
                                  width: 200,
                                ),
                              ),
                            ),
                          ),
                        ),
                      ),
                      Positioned.fill(
                        child: ColorFiltered(
                          colorFilter: ColorFilter.mode(Color.fromARGB(128, 255, 128, 0), BlendMode.srcATop),
                          child: Image.asset(
                            "assets/images/multi_effect.png", 
                            fit: BoxFit.contain,
                            height: 100,
                            width: 200,
                          ),
                        ),
                      ),
                    ],
                  ),
                ),
                Positioned(
                  height: 100,
                  left: 0,
                  top: 0,
                  width: 200,
                  child: Container(
                    decoration: BoxDecoration(
                      borderRadius: BorderRadius.circular(0.001),
                      border: Border.all(
                        color: Color.fromARGB(255, 255, 255, 0),
                        strokeAlign: BorderSide.strokeAlignOutside,
                        width: 2,
                      ),
                    ),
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
