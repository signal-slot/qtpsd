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
            height: 163,
            left: 19,
            top: 18,
            width: 162,
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned.fill(
                  child: Container(
                    height: 140,
                    width: 140,
                    decoration: BoxDecoration(
                      borderRadius: BorderRadius.circular(70),
                      color: Color.fromARGB(255, 255, 255, 255),
                    ),
                  ),
                ),
                Positioned.fill(
                  child: QtPsdPattern(
                    asset: "assets/images/ellipse_1_pattern.png",
                    filterQuality: FilterQuality.medium,
                    matrix: const <double>[0.3535533906, -0.3535533906, 0, 0, 0.3535533906, 0.3535533906, 0, 0, 0, 0, 1, 0, -19, -18, 0, 1],
                    path: Path()
                    ..fillType = PathFillType.evenOdd
                    ..moveTo(11, 82)
                    ..cubicTo(11, 43.3401, 42.3401, 12, 81, 12)
                    ..cubicTo(119.66, 12, 151, 43.3401, 151, 82)
                    ..cubicTo(151, 120.66, 119.66, 152, 81, 152)
                    ..cubicTo(42.3401, 152, 11, 120.66, 11, 82)
                    ..close(),
                    strokePosition: 2,
                    strokeWidth: 20,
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
