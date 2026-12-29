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
            height: 162,
            left: 19,
            top: 19,
            width: 162,
            child: PsdMaskGroup(
              child: Stack(
                clipBehavior: Clip.none,
                fit: StackFit.expand,
                children: [
                  Container(
                    decoration: BoxDecoration(
                      color: Color.fromARGB(255, 255, 0, 0),
                    ),
                  ),
                  Positioned(
                    height: 100,
                    left: 31,
                    top: 31,
                    width: 100,
                    child: PsdMaskApply(
                      outside: 0,
                      child: Image.asset(
                        "assets/images/dual_mask_mask.png", 
                        fit: BoxFit.fill,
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

// A layer with a raster layer mask: its content and the PsdMaskApply that
// carries the mask are painted in an isolated layer, so the mask only cuts
// this layer and never the backdrop
class PsdMaskGroup extends SingleChildRenderObjectWidget {
  const PsdMaskGroup({super.key, super.child});

  @override
  RenderObject createRenderObject(BuildContext context) => _PsdMaskGroupRender();
}

class _PsdMaskGroupRender extends RenderProxyBox {
  @override
  void paint(PaintingContext context, Offset offset) {
    if (child == null) return;
    context.canvas.saveLayer(null, Paint());
    context.paintChild(child!, offset);
    context.canvas.restore();
  }
}

// The layer mask: keeps what is painted before it in the PsdMaskGroup by the
// alpha of its child (the mask image, laid out on the mask's rect) and by
// `outside` (the mask's default colour) everywhere else
class PsdMaskApply extends SingleChildRenderObjectWidget {
  const PsdMaskApply({super.key, this.outside = 0.0, super.child});

  final double outside;

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _PsdMaskApplyRender(outside);

  @override
  void updateRenderObject(
      BuildContext context, covariant _PsdMaskApplyRender renderObject) {
    renderObject.outside = outside;
  }
}

class _PsdMaskApplyRender extends RenderProxyBox {
  _PsdMaskApplyRender(this._outside);

  double _outside;
  set outside(double value) {
    if (value == _outside) return;
    _outside = value;
    markNeedsPaint();
  }

  @override
  void paint(PaintingContext context, Offset offset) {
    final canvas = context.canvas;
    canvas.saveLayer(null, Paint()..blendMode = BlendMode.dstIn);
    if (_outside > 0) {
      canvas.drawPaint(Paint()..color = Color.fromRGBO(0, 0, 0, _outside));
      canvas.drawRect(offset & size, Paint()..blendMode = BlendMode.clear);
    }
    if (child != null) context.paintChild(child!, offset);
    canvas.restore();
  }
}
