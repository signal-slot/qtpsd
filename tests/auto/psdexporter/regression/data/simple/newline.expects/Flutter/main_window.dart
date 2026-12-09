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
            color: Color.fromARGB(255, 1, 36, 1),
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
                    color: Color.fromARGB(255, 234, 195, 195),
                    fontFamily: "Source Han Sans",
                    fontSize: 50,
                    fontVariations: [FontVariation.weight(500)],
                    fontWeight: FontWeight.w500,
                    height: 1.75,
                    letterSpacing: 5,
                  ),
                ),
                Positioned(
                  height: 98,
                  left: 2,
                  top: 1.84015,
                  width: 160,
                  child: Text(
                    "文字列中に\n改行", 
                    overflow: TextOverflow.visible,
                    softWrap: false,
                    textAlign: TextAlign.center,
                    textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                    textScaler: TextScaler.linear(1),
                    style: TextStyle(
                      color: Color.fromARGB(255, 234, 195, 195),
                      fontFamily: "Source Han Sans",
                      fontSize: 30,
                      fontVariations: [FontVariation.weight(500)],
                      fontWeight: FontWeight.w500,
                      height: 1.75,
                      letterSpacing: 3,
                    ),
                  ),
                ),
                Positioned(
                  height: 98,
                  left: 169,
                  top: 1.84015,
                  width: 144,
                  child: Text.rich(
                    TextSpan(
                      children: [
                        TextSpan(
                          text: "文字列",
                          style: TextStyle(
                            color: Color.fromARGB(255, 234, 195, 195),
                            fontFamily: "Koz Go Pr6N",
                            fontSize: 30,
                            fontVariations: [FontVariation.weight(400)],
                            fontWeight: FontWeight.w400,
                            height: 1.75,
                            letterSpacing: 3,
                          ),
                        ),
                        TextSpan(
                          text: "中",
                          style: TextStyle(
                            color: Color.fromARGB(255, 234, 195, 195),
                            fontFamily: "Koz Go Pr6N",
                            fontSize: 16,
                            fontVariations: [FontVariation.weight(400)],
                            fontWeight: FontWeight.w400,
                            height: 1.75,
                            letterSpacing: 1.59375,
                          ),
                        ),
                        TextSpan(
                          text: "に\n別",
                          style: TextStyle(
                            color: Color.fromARGB(255, 234, 195, 195),
                            fontFamily: "Koz Go Pr6N",
                            fontSize: 30,
                            fontVariations: [FontVariation.weight(400)],
                            fontWeight: FontWeight.w400,
                            height: 1.75,
                            letterSpacing: 3,
                          ),
                        ),
                        TextSpan(
                          text: "フォント",
                          style: TextStyle(
                            color: Color.fromARGB(255, 234, 195, 195),
                            fontFamily: "Source Han Sans",
                            fontSize: 18,
                            fontVariations: [FontVariation.weight(500)],
                            fontWeight: FontWeight.w500,
                            height: 1.75,
                            letterSpacing: 1.79688,
                          ),
                        ),
                      ],
                    ),
                    overflow: TextOverflow.visible,
                    softWrap: false,
                    textAlign: TextAlign.center,
                    textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                    textScaler: TextScaler.linear(1),
                  ),
                ),
                Positioned(
                  height: 98,
                  left: 25,
                  top: 101.84,
                  width: 86,
                  child: Text(
                    "Shift\n+改行", 
                    overflow: TextOverflow.visible,
                    softWrap: false,
                    textAlign: TextAlign.center,
                    textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                    textScaler: TextScaler.linear(1),
                    style: TextStyle(
                      color: Color.fromARGB(255, 234, 195, 195),
                      fontFamily: "Koz Go Pr6N",
                      fontSize: 30,
                      fontVariations: [FontVariation.weight(400)],
                      fontWeight: FontWeight.w400,
                      height: 1.75,
                      letterSpacing: 3,
                    ),
                  ),
                ),
                Positioned(
                  height: 116,
                  left: 160,
                  top: 100.784,
                  width: 158,
                  child: Text(
                    "段落テキストは折り返される", 
                    overflow: TextOverflow.visible,
                    textAlign: TextAlign.center,
                    textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                    textScaler: TextScaler.linear(1),
                    style: TextStyle(
                      color: Color.fromARGB(255, 234, 195, 195),
                      fontFamily: "Koz Go Pr6N",
                      fontSize: 24,
                      fontVariations: [FontVariation.weight(400)],
                      fontWeight: FontWeight.w400,
                      height: 1.75,
                      letterSpacing: 2.39063,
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
