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
            bottom: 0,
            left: 0,
            right: 0,
            top: 0,
            child: PsdClipGroup(
              child: Stack(
                clipBehavior: Clip.none,
                fit: StackFit.expand,
                children: [
                  Positioned(
                    height: 120,
                    left: 40,
                    top: 40,
                    width: 120,
                    child: Image.asset(
                      "assets/images/clip_base.png", 
                      fit: BoxFit.contain,
                      height: 120,
                      width: 120,
                    ),
                  ),
                  PsdClipped(
                    child: Stack(
                      clipBehavior: Clip.none,
                      fit: StackFit.expand,
                      children: [
                        Positioned(
                          height: 200,
                          left: 0,
                          top: 0,
                          width: 200,
                          child: Image.asset(
                            "assets/images/clipped_1.png", 
                            fit: BoxFit.contain,
                            height: 200,
                            width: 200,
                          ),
                        ),
                      ],
                    ),
                  ),
                  PsdClipped(
                    child: Stack(
                      clipBehavior: Clip.none,
                      fit: StackFit.expand,
                      children: [
                        Positioned(
                          height: 100,
                          left: 0,
                          top: 0,
                          width: 200,
                          child: Image.asset(
                            "assets/images/clipped_2.png", 
                            fit: BoxFit.contain,
                            height: 100,
                            width: 200,
                          ),
                        ),
                      ],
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

// A clipping group: the base layer and the layers clipped to it are painted
// in an isolated layer so the clipped content can only land on the base
class PsdClipGroup extends SingleChildRenderObjectWidget {
  const PsdClipGroup({super.key, super.child});

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _PsdClipLayerRender(BlendMode.srcOver);
}

// Paints its child only where the backdrop (the base layer) has alpha. The
// clipped layer's opacity is applied here: an Opacity widget would composite
// outside this saveLayer and escape the clip
class PsdClipped extends SingleChildRenderObjectWidget {
  const PsdClipped({super.key, this.opacity = 1.0, super.child});

  final double opacity;

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _PsdClipLayerRender(BlendMode.srcATop, opacity);

  @override
  void updateRenderObject(
      BuildContext context, covariant _PsdClipLayerRender renderObject) {
    renderObject.opacity = opacity;
  }
}

class _PsdClipLayerRender extends RenderProxyBox {
  _PsdClipLayerRender(this._blendMode, [this._opacity = 1.0]);

  final BlendMode _blendMode;

  double _opacity;
  set opacity(double value) {
    if (value == _opacity) return;
    _opacity = value;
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
