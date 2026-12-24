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
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned(
                  height: 240,
                  left: 0,
                  top: 0,
                  width: 320,
                  child: ClipRect(
                    child: Container(
                      color: Color.fromARGB(255, 247, 231, 144),
                      child: Transform.translate(
                        offset: Offset(0, 0),
                        child: OverflowBox(
                          alignment: Alignment.topLeft,
                          maxHeight: 240,
                          maxWidth: 320,
                          minHeight: 240,
                          minWidth: 320,
                          child: Stack(
                            clipBehavior: Clip.none,
                            children: [
                              Positioned(
                                height: 49,
                                left: 48.5,
                                top: 71.8401,
                                width: 160,
                                child: Text(
                                  "Example1", 
                                  overflow: TextOverflow.visible,
                                  softWrap: false,
                                  textAlign: TextAlign.center,
                                  textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                                  textScaler: TextScaler.linear(1),
                                  style: TextStyle(
                                    color: Color.fromARGB(255, 0, 0, 0),
                                    fontFamily: "Source Han Sans",
                                    fontSize: 30,
                                    fontVariations: [FontVariation.weight(500)],
                                    fontWeight: FontWeight.w500,
                                    height: 1.75,
                                    letterSpacing: 3,
                                  ),
                                ),
                              ),
                            ],
                          ),
                        ),
                      ),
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
