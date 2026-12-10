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
            height: 162,
            left: 19,
            top: 19,
            width: 262,
            child: Container(
              decoration: BoxDecoration(
                color: Color.fromARGB(255, 0, 100, 200),
              ),
            ),
          ),
          Positioned(
            height: 32,
            left: 21,
            top: 92.7344,
            width: 107,
            child: Text(
              "CLICK ME", 
              overflow: TextOverflow.visible,
              softWrap: false,
              textAlign: TextAlign.center,
              textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
              textScaler: TextScaler.linear(1),
              style: TextStyle(
                color: Color.fromARGB(255, 255, 255, 255),
                fontFamily: "Roboto",
                fontSize: 24,
                fontVariations: [FontVariation.weight(700)],
                fontWeight: FontWeight.w700,
                height: 1.75,
              ),
            ),
          ),
        ],
      ),
    );
  }
}
