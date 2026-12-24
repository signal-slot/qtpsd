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
                              Container(
                                child: Stack(
                                  children: [
                                    Positioned(
                                      height: 52,
                                      left: 39,
                                      top: 49,
                                      width: 182,
                                      child: Container(
                                        decoration: BoxDecoration(
                                          borderRadius: BorderRadius.circular(20),
                                          color: Color.fromARGB(255, 212, 245, 201),
                                        ),
                                      ),
                                    ),
                                    Container(
                                      child: Stack(
                                        children: [
                                          Positioned(
                                            height: 13,
                                            left: 72,
                                            top: 89,
                                            width: 139,
                                            child: Container(
                                              decoration: BoxDecoration(
                                                color: Color.fromARGB(255, 33, 121, 3),
                                              ),
                                            ),
                                          ),
                                          Positioned(
                                            height: 14,
                                            left: 79,
                                            top: 81,
                                            width: 25,
                                            child: Container(
                                              decoration: BoxDecoration(
                                                color: Color.fromARGB(255, 94, 136, 231),
                                              ),
                                            ),
                                          ),
                                        ],
                                      ),
                                    ),
                                    Positioned(
                                      height: 49,
                                      left: 48.5,
                                      top: 54.8401,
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
                              Container(
                                child: Stack(
                                  children: [
                                    Positioned(
                                      height: 52,
                                      left: 39,
                                      top: 134,
                                      width: 182,
                                      child: Container(
                                        decoration: BoxDecoration(
                                          borderRadius: BorderRadius.circular(20),
                                          color: Color.fromARGB(255, 212, 245, 201),
                                        ),
                                      ),
                                    ),
                                    Container(
                                      child: Stack(
                                        children: [
                                          Positioned(
                                            height: 12,
                                            left: 72,
                                            top: 174,
                                            width: 139,
                                            child: Container(
                                              decoration: BoxDecoration(
                                                color: Color.fromARGB(255, 33, 121, 3),
                                              ),
                                            ),
                                          ),
                                          Positioned(
                                            height: 14,
                                            left: 179,
                                            top: 166,
                                            width: 25,
                                            child: Container(
                                              decoration: BoxDecoration(
                                                color: Color.fromARGB(255, 94, 136, 231),
                                              ),
                                            ),
                                          ),
                                        ],
                                      ),
                                    ),
                                    Positioned(
                                      height: 49,
                                      left: 48.5,
                                      top: 134.84,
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
