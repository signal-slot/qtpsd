import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 240,
      width: 300,
      child: Stack(
        children: [
          Positioned(
            height: 240,
            left: 0,
            top: 0,
            width: 300,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 240,
              width: 300,
            ),
          ),
          Positioned(
            height: 222,
            left: 24,
            top: 13.8008,
            width: 250,
            child: Text(
              "A first item long enough to wrap onto a second line\nA second item that also wraps inside the box\nShort", 
              overflow: TextOverflow.visible,
              textAlign: TextAlign.left,
              textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
              textScaler: TextScaler.linear(1),
              style: TextStyle(
                color: Color.fromARGB(255, 0, 0, 0),
                fontFamily: "Roboto",
                fontSize: 18,
                fontVariations: [FontVariation.weight(400)],
                fontWeight: FontWeight.w400,
                height: 1.2,
              ),
            ),
          ),
        ],
      ),
    );
  }
}
