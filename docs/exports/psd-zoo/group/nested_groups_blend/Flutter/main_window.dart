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
            child: Image.asset(
              "assets/images/base.png", 
              fit: BoxFit.contain,
              height: 200,
              width: 200,
            ),
          ),
          PsdNativeBlend(
            blendMode: BlendMode.screen,
            child: Container(
              child: Stack(
                children: [
                  PsdNativeBlend(
                    blendMode: BlendMode.multiply,
                    child: Container(
                      child: Stack(
                        children: [
                          Positioned(
                            height: 200,
                            left: 0,
                            top: 0,
                            width: 200,
                            child: Image.asset(
                              "assets/images/content.png", 
                              fit: BoxFit.contain,
                              height: 200,
                              width: 200,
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
