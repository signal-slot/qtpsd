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
            width: 100,
            child: OverflowBox(
              alignment: Alignment.topCenter,
              maxHeight: double.infinity,
              minHeight: 0,
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                mainAxisSize: MainAxisSize.min,
                children: [
                  Row(
                    crossAxisAlignment: CrossAxisAlignment.baseline,
                    textBaseline: TextBaseline.alphabetic,
                    children: [
                      SizedBox(
                        width: 26.3906,
                        child: Text.rich(
                          TextSpan(
                            style: TextStyle(
                              color: Color.fromARGB(255, 0, 0, 0),
                              fontFamily: "Times New Roman",
                              fontSize: 24,
                              fontVariations: [FontVariation.weight(400)],
                              fontWeight: FontWeight.w400,
                              height: 1.2,
                              shadows: [
                                Shadow(
                                  blurRadius: 3,
                                  color: Color.fromARGB(153, 0, 0, 0),
                                  offset: Offset(1.5, 2.59808),
                                ),
                              ],
                            ),
                            children: [
                              WidgetSpan(
                                alignment: PlaceholderAlignment.baseline,
                                baseline: TextBaseline.alphabetic,
                                child: SizedBox(
                                  height: 0,
                                  width: 0,
                                  child: Stack(
                                    clipBehavior: Clip.none,
                                    children: [
                                      Positioned(
                                        left: 1.61531,
                                        top: -11.388,
                                        child: Container(
                                          height: 5.16,
                                          width: 5.16,
                                          decoration: BoxDecoration(
                                            color: Color.fromARGB(255, 0, 0, 0),
                                            shape: BoxShape.circle,
                                          ),
                                        ),
                                      ),
                                    ],
                                  ),
                                ),
                              ),
                            ],
                          ),
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textScaler: TextScaler.linear(1),
                        ),
                      ),
                      Expanded(
                        child: Text(
                          "Apples", 
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textAlign: TextAlign.left,
                          textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: true),
                          textScaler: TextScaler.linear(1),
                          style: TextStyle(
                            color: Color.fromARGB(255, 0, 0, 0),
                            fontFamily: "Roboto",
                            fontSize: 24,
                            fontVariations: [FontVariation.weight(400)],
                            fontWeight: FontWeight.w400,
                            height: 1.2,
                            shadows: [
                              Shadow(
                                blurRadius: 3,
                                color: Color.fromARGB(153, 0, 0, 0),
                                offset: Offset(1.5, 2.59808),
                              ),
                            ],
                          ),
                        ),
                      ),
                    ],
                  ),
                  Row(
                    crossAxisAlignment: CrossAxisAlignment.baseline,
                    textBaseline: TextBaseline.alphabetic,
                    children: [
                      SizedBox(
                        width: 26.3906,
                        child: Text.rich(
                          TextSpan(
                            style: TextStyle(
                              color: Color.fromARGB(255, 0, 0, 0),
                              fontFamily: "Times New Roman",
                              fontSize: 24,
                              fontVariations: [FontVariation.weight(400)],
                              fontWeight: FontWeight.w400,
                              height: 1.2,
                              shadows: [
                                Shadow(
                                  blurRadius: 3,
                                  color: Color.fromARGB(153, 0, 0, 0),
                                  offset: Offset(1.5, 2.59808),
                                ),
                              ],
                            ),
                            children: [
                              WidgetSpan(
                                alignment: PlaceholderAlignment.baseline,
                                baseline: TextBaseline.alphabetic,
                                child: SizedBox(
                                  height: 0,
                                  width: 0,
                                  child: Stack(
                                    clipBehavior: Clip.none,
                                    children: [
                                      Positioned(
                                        left: 1.61531,
                                        top: -11.388,
                                        child: Container(
                                          height: 5.16,
                                          width: 5.16,
                                          decoration: BoxDecoration(
                                            color: Color.fromARGB(255, 0, 0, 0),
                                            shape: BoxShape.circle,
                                          ),
                                        ),
                                      ),
                                    ],
                                  ),
                                ),
                              ),
                            ],
                          ),
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textScaler: TextScaler.linear(1),
                        ),
                      ),
                      Expanded(
                        child: Text(
                          "Pears", 
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textAlign: TextAlign.left,
                          textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: true, applyHeightToLastDescent: true),
                          textScaler: TextScaler.linear(1),
                          style: TextStyle(
                            color: Color.fromARGB(255, 0, 0, 0),
                            fontFamily: "Roboto",
                            fontSize: 24,
                            fontVariations: [FontVariation.weight(400)],
                            fontWeight: FontWeight.w400,
                            height: 1.2,
                            shadows: [
                              Shadow(
                                blurRadius: 3,
                                color: Color.fromARGB(153, 0, 0, 0),
                                offset: Offset(1.5, 2.59808),
                              ),
                            ],
                          ),
                        ),
                      ),
                    ],
                  ),
                  Row(
                    crossAxisAlignment: CrossAxisAlignment.baseline,
                    textBaseline: TextBaseline.alphabetic,
                    children: [
                      SizedBox(
                        width: 26.3906,
                        child: Text.rich(
                          TextSpan(
                            style: TextStyle(
                              color: Color.fromARGB(255, 0, 0, 0),
                              fontFamily: "Times New Roman",
                              fontSize: 24,
                              fontVariations: [FontVariation.weight(400)],
                              fontWeight: FontWeight.w400,
                              height: 1.2,
                              shadows: [
                                Shadow(
                                  blurRadius: 3,
                                  color: Color.fromARGB(153, 0, 0, 0),
                                  offset: Offset(1.5, 2.59808),
                                ),
                              ],
                            ),
                            children: [
                              WidgetSpan(
                                alignment: PlaceholderAlignment.baseline,
                                baseline: TextBaseline.alphabetic,
                                child: SizedBox(
                                  height: 0,
                                  width: 0,
                                  child: Stack(
                                    clipBehavior: Clip.none,
                                    children: [
                                      Positioned(
                                        left: 1.61531,
                                        top: -11.388,
                                        child: Container(
                                          height: 5.16,
                                          width: 5.16,
                                          decoration: BoxDecoration(
                                            color: Color.fromARGB(255, 0, 0, 0),
                                            shape: BoxShape.circle,
                                          ),
                                        ),
                                      ),
                                    ],
                                  ),
                                ),
                              ),
                            ],
                          ),
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textScaler: TextScaler.linear(1),
                        ),
                      ),
                      Expanded(
                        child: Text(
                          "Plums", 
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textAlign: TextAlign.left,
                          textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: true, applyHeightToLastDescent: false),
                          textScaler: TextScaler.linear(1),
                          style: TextStyle(
                            color: Color.fromARGB(255, 0, 0, 0),
                            fontFamily: "Roboto",
                            fontSize: 24,
                            fontVariations: [FontVariation.weight(400)],
                            fontWeight: FontWeight.w400,
                            height: 1.2,
                            shadows: [
                              Shadow(
                                blurRadius: 3,
                                color: Color.fromARGB(153, 0, 0, 0),
                                offset: Offset(1.5, 2.59808),
                              ),
                            ],
                          ),
                        ),
                      ),
                    ],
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
