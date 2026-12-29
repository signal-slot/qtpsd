import './qtpsd_path.dart';
import './qtpsd_stroke.dart';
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
                      color: Color.fromARGB(255, 240, 240, 240),
                    ),
                  ),
                ),
                Positioned.fill(
                  child: QtPsdStroke(
                    gradientRect: Rect.fromLTWH(0, 0, 122, 122),
                    path: Path()
                    ..fillType = PathFillType.evenOdd
                    ..moveTo(0.999998, 0.999998)
                    ..lineTo(121, 0.999998)
                    ..lineTo(121, 121)
                    ..lineTo(0.999998, 121)
                    ..lineTo(0.999998, 0.999998)
                    ..close(),
                    position: 1,
                    width: 16,
                    gradient: LinearGradient(
                      begin: Alignment(-1, 1),
                      colors: [
                        Color.fromARGB(255, 255, 0, 0),
                        Color.fromARGB(255, 255, 0, 0),
                        Color.fromARGB(255, 255, 0, 0),
                        Color.fromARGB(255, 0, 0, 255),
                      ],
                      end: Alignment(1, -1),
                      stops: [
                        0,
                        2e-05,
                        0.99998,
                        1,
                      ],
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
