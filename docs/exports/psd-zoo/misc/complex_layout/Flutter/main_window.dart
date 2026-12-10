import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 300,
      width: 400,
      child: Stack(
        children: [
          Positioned(
            height: 300,
            left: 0,
            top: 0,
            width: 400,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 300,
              width: 400,
            ),
          ),
          Container(
            child: Stack(
              children: [
                Positioned(
                  height: 300,
                  left: 0,
                  top: 0,
                  width: 400,
                  child: Image.asset(
                    "assets/images/bg_color.png", 
                    fit: BoxFit.contain,
                    height: 300,
                    width: 400,
                  ),
                ),
              ],
            ),
          ),
          Container(
            child: Stack(
              children: [
                Positioned(
                  height: 242,
                  left: 49,
                  top: 29,
                  width: 302,
                  child: Container(
                    decoration: BoxDecoration(
                      color: Color.fromARGB(255, 255, 255, 255),
                    ),
                  ),
                ),
                Positioned(
                  height: 26,
                  left: 80,
                  top: 61.4453,
                  width: 87,
                  child: Text(
                    "Card Title", 
                    overflow: TextOverflow.visible,
                    softWrap: false,
                    textAlign: TextAlign.left,
                    textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                    textScaler: TextScaler.linear(1),
                    style: TextStyle(
                      color: Color.fromARGB(255, 30, 30, 30),
                      fontFamily: "Roboto",
                      fontSize: 20,
                      fontVariations: [FontVariation.weight(700)],
                      fontWeight: FontWeight.w700,
                      height: 1.75,
                    ),
                  ),
                ),
                Positioned(
                  height: 121,
                  left: 80,
                  top: 106.867,
                  width: 250,
                  child: Text(
                    "This is body text in a card layout with multiple layers and groups.", 
                    overflow: TextOverflow.visible,
                    textAlign: TextAlign.left,
                    textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                    textScaler: TextScaler.linear(1),
                    style: TextStyle(
                      color: Color.fromARGB(255, 80, 80, 80),
                      fontFamily: "Roboto",
                      fontSize: 12,
                      fontVariations: [FontVariation.weight(400)],
                      fontWeight: FontWeight.w400,
                      height: 1.75,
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
