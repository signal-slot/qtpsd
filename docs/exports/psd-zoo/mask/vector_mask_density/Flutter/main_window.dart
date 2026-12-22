import './qtpsd_path.dart';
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
              fit: StackFit.expand,
              children: [
                Positioned(
                  height: 200,
                  left: -19,
                  top: -19,
                  width: 200,
                  child: Container(
                    decoration: ShapeDecoration(
                      color: Color.fromARGB(127, 0, 128, 255),
                      shape: QtPsdPathBorder(
                        path: Path()
                        ..fillType = PathFillType.evenOdd
                        ..moveTo(20, 20)
                        ..lineTo(180, 20)
                        ..lineTo(180, 180)
                        ..lineTo(20, 180)
                        ..lineTo(20, 20)
                        ..moveTo(0, 0)
                        ..lineTo(200, 0)
                        ..lineTo(200, 200)
                        ..lineTo(0, 200)
                        ..lineTo(0, 0)
                        ..close(),
                      ),
                    ),
                  ),
                ),
                ClipPath.shape(
                  shape: QtPsdPathBorder(
                    path: Path()
                    ..fillType = PathFillType.evenOdd
                    ..moveTo(1, 1)
                    ..lineTo(161, 1)
                    ..lineTo(161, 161)
                    ..lineTo(1, 161)
                    ..lineTo(1, 1)
                    ..close(),
                  ),
                  child: Container(
                    decoration: BoxDecoration(
                      color: Color.fromARGB(255, 0, 128, 255),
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
