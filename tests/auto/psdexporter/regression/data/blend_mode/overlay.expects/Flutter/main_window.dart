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
            child: PsdNativeBlend(
              blendMode: BlendMode.overlay,
              child: Image.asset(
                "assets/images/overlay_layer.png", 
                fit: BoxFit.contain,
                height: 200,
                width: 200,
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
  const PsdNativeBlend({super.key, required this.blendMode, super.child});

  final BlendMode blendMode;

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _PsdNativeBlendRender(blendMode);

  @override
  void updateRenderObject(
      BuildContext context, covariant _PsdNativeBlendRender renderObject) {
    renderObject.blendMode = blendMode;
  }
}

class _PsdNativeBlendRender extends RenderProxyBox {
  _PsdNativeBlendRender(this._blendMode);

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
        .saveLayer(offset & size, Paint()..blendMode = _blendMode);
    context.paintChild(child!, offset);
    context.canvas.restore();
  }
}
