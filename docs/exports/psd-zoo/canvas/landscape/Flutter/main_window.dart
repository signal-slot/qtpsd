import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 1080,
      width: 1920,
      child: Stack(
        children: [
          Positioned(
            height: 1080,
            left: 0,
            top: 0,
            width: 1920,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 1080,
              width: 1920,
            ),
          ),
          Positioned(
            height: 63,
            left: 800,
            top: 495.469,
            width: 234,
            child: Text(
              "Landscape", 
              overflow: TextOverflow.visible,
              softWrap: false,
              textAlign: TextAlign.left,
              textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
              textScaler: TextScaler.linear(1),
              style: TextStyle(
                color: Color.fromARGB(255, 0, 0, 0),
                fontFamily: "Roboto",
                fontSize: 48,
                fontVariations: [FontVariation.weight(400)],
                fontWeight: FontWeight.w400,
                height: 1.75,
              ),
            ),
          ),
        ],
      ),
    );
  }
}
