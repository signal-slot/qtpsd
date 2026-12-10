import './qtpsd_path.dart';
import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 200,
      width: 300,
      child: Stack(
        children: [
          Positioned(
            height: 200,
            left: 0,
            top: 0,
            width: 300,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 200,
              width: 300,
            ),
          ),
          Positioned(
            height: 102,
            left: 19,
            top: 49,
            width: 262,
            child: Container(
              decoration: ShapeDecoration(
                color: Color.fromARGB(255, 255, 128, 0),
                shape: QtPsdPathBorder(
                  path: Path()
                  ..fillType = PathFillType.evenOdd
                  ..moveTo(261, 51)
                  ..cubicTo(261, 78.6142, 202.797, 101, 131, 101)
                  ..cubicTo(59.203, 101, 0.999999, 78.6142, 0.999999, 51)
                  ..cubicTo(0.999999, 23.3858, 59.203, 1, 131, 1)
                  ..cubicTo(202.797, 1, 261, 23.3858, 261, 51)
                  ..close(),
                ),
              ),
            ),
          ),
        ],
      ),
    );
  }
}
