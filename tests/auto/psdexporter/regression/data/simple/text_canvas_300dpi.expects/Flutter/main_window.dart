import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 240,
      width: 640,
      child: Stack(
        children: [
          Container(
            color: Color.fromARGB(255, 1, 36, 1),
            height: 240,
            width: 640,
            child: Stack(
              children: [
                Positioned(
                  height: 81,
                  left: 30,
                  top: 16.4002,
                  width: 120,
                  child: Text(
                    "12pt", 
                    overflow: TextOverflow.visible,
                    softWrap: false,
                    textAlign: TextAlign.center,
                    textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                    textScaler: TextScaler.linear(1),
                    style: TextStyle(
                      color: Color.fromARGB(255, 255, 255, 255),
                      fontFamily: "Source Han Sans",
                      fontSize: 50,
                      fontVariations: [FontVariation.weight(500)],
                      fontWeight: FontWeight.w500,
                      height: 1.75,
                      letterSpacing: 5,
                    ),
                  ),
                ),
                Positioned(
                  height: 242,
                  left: 150,
                  top: 19.2007,
                  width: 478,
                  child: Text(
                    "150px", 
                    overflow: TextOverflow.visible,
                    softWrap: false,
                    textAlign: TextAlign.center,
                    textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                    textScaler: TextScaler.linear(1),
                    style: TextStyle(
                      color: Color.fromARGB(255, 255, 255, 255),
                      fontFamily: "Source Han Sans",
                      fontSize: 150,
                      fontVariations: [FontVariation.weight(500)],
                      fontWeight: FontWeight.w500,
                      height: 1.75,
                      letterSpacing: 15,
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
