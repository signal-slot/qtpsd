import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 240,
      width: 320,
      child: Stack(
        children: [
          Container(
            color: Color.fromARGB(255, 27, 134, 138),
            height: 240,
            width: 320,
            child: Stack(
              children: [
                Text(
                  "", 
                  overflow: TextOverflow.visible,
                  softWrap: false,
                  textAlign: TextAlign.center,
                  textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                  textScaler: TextScaler.linear(1),
                  style: TextStyle(
                    color: Color.fromARGB(255, 0, 0, 0),
                    fontFamily: "Source Han Sans",
                    fontSize: 50,
                    fontVariations: [FontVariation.weight(500)],
                    fontWeight: FontWeight.w500,
                    height: 1.75,
                    letterSpacing: 5,
                  ),
                ),
                Positioned(
                  height: 100,
                  left: 29,
                  top: 19,
                  width: 242,
                  child: Container(
                    margin: EdgeInsets.fromLTRB(1, 0.999995, 1, 2),
                    decoration: BoxDecoration(
                      color: Color.fromARGB(255, 168, 246, 237),
                    ),
                  ),
                ),
                Positioned(
                  height: 52,
                  left: 29,
                  top: 19,
                  width: 242,
                  child: Container(
                    margin: EdgeInsets.fromLTRB(1, 0.999995, 1, 0.999995),
                    decoration: BoxDecoration(
                      color: Color.fromARGB(255, 127, 100, 246),
                    ),
                  ),
                ),
                Positioned(
                  height: 12,
                  left: 30,
                  top: 6.40024,
                  width: 239,
                  child: Text(
                    "shooting", 
                    overflow: TextOverflow.visible,
                    softWrap: false,
                    textAlign: TextAlign.center,
                    textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                    textScaler: TextScaler.linear(1),
                    style: TextStyle(
                      color: Color.fromARGB(255, 0, 0, 0),
                      fontFamily: "Source Han Sans",
                      fontSize: 50,
                      fontVariations: [FontVariation.weight(500)],
                      fontWeight: FontWeight.w500,
                      height: 0.24,
                      letterSpacing: 5,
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
