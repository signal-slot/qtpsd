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
            height: 122,
            left: 39,
            top: 39,
            width: 122,
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned.fill(
                  child: Container(
                    decoration: BoxDecoration(
                      borderRadius: BorderRadius.circular(60),
                      color: Color.fromARGB(255, 240, 240, 240),
                    ),
                  ),
                ),
                Positioned.fill(
                  child: QtPsdPattern(
                    asset: "assets/images/ellipse_1_pattern.png",
                    filterQuality: FilterQuality.low,
                    matrix: const <double>[0.7071067812, -0.7071067812, 0, 0, 0.7071067812, 0.7071067812, 0, 0, 0, 0, 1, 0, -39, -39, 0, 1],
                    path: Path()
                    ..fillType = PathFillType.evenOdd
                    ..moveTo(0.999998, 61)
                    ..cubicTo(0.999998, 27.8629, 27.8629, 0.999998, 61, 0.999998)
                    ..cubicTo(94.1371, 0.999998, 121, 27.8629, 121, 61)
                    ..cubicTo(121, 94.1371, 94.1371, 121, 61, 121)
                    ..cubicTo(27.8629, 121, 0.999998, 94.1371, 0.999998, 61)
                    ..close(),
                    strokePosition: 0,
                    strokeWidth: 16,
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
