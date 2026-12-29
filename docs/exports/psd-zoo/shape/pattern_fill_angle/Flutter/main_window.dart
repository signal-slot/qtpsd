import './qtpsd_path.dart';
import './qtpsd_pattern.dart';
import 'package:flutter/material.dart';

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
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned.fill(
                  child: QtPsdPattern(
                    asset: "assets/images/ellipse_1_pattern.png",
                    filterQuality: FilterQuality.low,
                    matrix: const <double>[0.8660254038, -0.5, 0, 0, 0.5, 0.8660254038, 0, 0, 0, 0, 1, 0, -19, -19, 0, 1],
                    path: Path()
                    ..fillType = PathFillType.evenOdd
                    ..moveTo(1, 81)
                    ..cubicTo(1, 36.8172, 36.8172, 1, 81, 1)
                    ..cubicTo(125.183, 1, 161, 36.8172, 161, 81)
                    ..cubicTo(161, 125.183, 125.183, 161, 81, 161)
                    ..cubicTo(36.8172, 161, 1, 125.183, 1, 81)
                    ..close(),
                  ),
                ),
                Positioned.fill(
                  child: Container(
                    decoration: BoxDecoration(
                      borderRadius: BorderRadius.circular(80),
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
