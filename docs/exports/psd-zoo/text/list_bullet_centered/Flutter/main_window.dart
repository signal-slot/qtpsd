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
            left: 120,
            top: 37.7344,
            width: 87,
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
                          "One", 
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textAlign: TextAlign.center,
                          textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: true),
                          textScaler: TextScaler.linear(1),
                          style: TextStyle(
                            color: Color.fromARGB(255, 0, 0, 0),
                            fontFamily: "Roboto",
                            fontSize: 24,
                            fontVariations: [FontVariation.weight(400)],
                            fontWeight: FontWeight.w400,
                            height: 1.2,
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
                          "Two", 
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textAlign: TextAlign.center,
                          textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: true, applyHeightToLastDescent: true),
                          textScaler: TextScaler.linear(1),
                          style: TextStyle(
                            color: Color.fromARGB(255, 0, 0, 0),
                            fontFamily: "Roboto",
                            fontSize: 24,
                            fontVariations: [FontVariation.weight(400)],
                            fontWeight: FontWeight.w400,
                            height: 1.2,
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
                          "Three", 
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textAlign: TextAlign.center,
                          textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: true, applyHeightToLastDescent: false),
                          textScaler: TextScaler.linear(1),
                          style: TextStyle(
                            color: Color.fromARGB(255, 0, 0, 0),
                            fontFamily: "Roboto",
                            fontSize: 24,
                            fontVariations: [FontVariation.weight(400)],
                            fontWeight: FontWeight.w400,
                            height: 1.2,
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
