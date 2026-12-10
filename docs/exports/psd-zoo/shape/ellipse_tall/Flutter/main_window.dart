import './qtpsd_path.dart';
import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 300,
      width: 200,
      child: Stack(
        children: [
          Positioned(
            height: 300,
            left: 0,
            top: 0,
            width: 200,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 300,
              width: 200,
            ),
          ),
          Positioned(
            height: 262,
            left: 49,
            top: 19,
            width: 102,
            child: Container(
              decoration: ShapeDecoration(
                color: Color.fromARGB(255, 0, 200, 128),
                shape: QtPsdPathBorder(
                  path: Path()
                  ..fillType = PathFillType.evenOdd
                  ..moveTo(101, 131)
                  ..cubicTo(101, 202.797, 78.6142, 261, 51, 261)
                  ..cubicTo(23.3858, 261, 1, 202.797, 1, 131)
                  ..cubicTo(1, 59.203, 23.3858, 0.999999, 51, 0.999999)
                  ..cubicTo(78.6142, 0.999999, 101, 59.203, 101, 131)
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
