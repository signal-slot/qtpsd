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
            height: 96,
            left: 45,
            top: 37.7344,
            width: 89,
            child: Text.rich(
              TextSpan(
                children: [
                  TextSpan(
                    text: "Red\n",
                    style: TextStyle(
                      color: Color.fromARGB(255, 220, 0, 0),
                      fontFamily: "Roboto",
                      fontSize: 24,
                      fontVariations: [FontVariation.weight(400)],
                      fontWeight: FontWeight.w400,
                      height: 1.2,
                    ),
                  ),
                  TextSpan(
                    text: "Green\n",
                    style: TextStyle(
                      color: Color.fromARGB(255, 0, 150, 0),
                      fontFamily: "Roboto",
                      fontSize: 24,
                      fontVariations: [FontVariation.weight(400)],
                      fontWeight: FontWeight.w400,
                      height: 1.2,
                    ),
                  ),
                  TextSpan(
                    text: "Blue",
                    style: TextStyle(
                      color: Color.fromARGB(255, 0, 0, 220),
                      fontFamily: "Roboto",
                      fontSize: 24,
                      fontVariations: [FontVariation.weight(400)],
                      fontWeight: FontWeight.w400,
                      height: 1.2,
                    ),
                  ),
                ],
              ),
              overflow: TextOverflow.visible,
              softWrap: false,
              textAlign: TextAlign.left,
              textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
              textScaler: TextScaler.linear(1),
            ),
          ),
        ],
      ),
    );
  }
}
