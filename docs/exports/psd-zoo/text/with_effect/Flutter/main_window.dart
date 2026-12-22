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
            height: 63,
            left: 20,
            top: 95.4688,
            width: 173,
            child: Text(
              "STYLED", 
              overflow: TextOverflow.visible,
              softWrap: false,
              textAlign: TextAlign.left,
              textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
              textScaler: TextScaler.linear(1),
              style: TextStyle(
                color: Color.fromARGB(255, 200, 50, 50),
                fontFamily: "Roboto",
                fontSize: 48,
                fontVariations: [FontVariation.weight(700)],
                fontWeight: FontWeight.w700,
                height: 1.75,
                shadows: [
                  Shadow(
                    blurRadius: 5,
                    color: Color.fromARGB(191, 0, 0, 0),
                    offset: Offset(2.5, 4.33013),
                  ),
                ],
              ),
            ),
          ),
        ],
      ),
    );
  }
}
