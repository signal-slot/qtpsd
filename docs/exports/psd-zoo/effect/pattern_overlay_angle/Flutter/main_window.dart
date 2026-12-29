import './qtpsd_path.dart';
import './qtpsd_pattern.dart';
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
            height: 142,
            left: 29,
            top: 29,
            width: 142,
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned.fill(
                  child: Container(
                    decoration: BoxDecoration(
                      color: Color.fromARGB(255, 128, 128, 128),
                    ),
                  ),
                ),
                Positioned.fill(
                  child: PsdNativeBlend(
                    blendMode: BlendMode.srcOver,
                    opacity: 1,
                    child: QtPsdPattern(
                      asset: "assets/images/rectangle_1_pattern.png",
                      filterQuality: FilterQuality.low,
                      matrix: const <double>[0.8660254038, -0.5, 0, 0, 0.5, 0.8660254038, 0, 0, 0, 0, 1, 0, -29, -29, 0, 1],
                      path: Path()
                      ..fillType = PathFillType.evenOdd
                      ..moveTo(0.999995, 0.999995)
                      ..lineTo(141, 0.999995)
                      ..lineTo(141, 141)
                      ..lineTo(0.999995, 141)
                      ..lineTo(0.999995, 0.999995)
                      ..close(),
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
