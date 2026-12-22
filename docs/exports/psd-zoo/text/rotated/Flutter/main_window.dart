import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 300,
      width: 300,
      child: Stack(
        children: [
          Positioned(
            height: 300,
            left: 0,
            top: 0,
            width: 300,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 300,
              width: 300,
            ),
          ),
          Positioned(
            height: 39,
            left: 89.2656,
            top: 82.2647,
            width: 98,
            child: Transform.rotate(
              alignment: Alignment.topLeft,
              angle: 0.785398,
              origin: Offset(0, 27.832),
              child: Text(
                "Rotated", 
                overflow: TextOverflow.visible,
                softWrap: false,
                textAlign: TextAlign.left,
                textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                textScaler: TextScaler.linear(1),
                style: TextStyle(
                  color: Color.fromARGB(255, 0, 0, 0),
                  fontFamily: "Roboto",
                  fontSize: 30,
                  fontVariations: [FontVariation.weight(700)],
                  fontWeight: FontWeight.w700,
                  height: 1.75,
                ),
              ),
            ),
          ),
        ],
      ),
    );
  }
}
