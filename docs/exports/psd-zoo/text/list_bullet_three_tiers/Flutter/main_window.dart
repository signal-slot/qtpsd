import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 220,
      width: 300,
      child: Stack(
        children: [
          Positioned(
            height: 220,
            left: 0,
            top: 0,
            width: 300,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 220,
              width: 300,
            ),
          ),
          Positioned(
            height: 130,
            left: 30,
            top: 25.4453,
            width: 136,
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
                        width: 25,
                        child: Text.rich(
                          TextSpan(
                            style: TextStyle(
                              color: Color.fromARGB(255, 0, 0, 0),
                              fontFamily: "Times New Roman",
                              fontSize: 20,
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
                                        left: 1.35,
                                        top: -9.49,
                                        child: Container(
                                          height: 4.3,
                                          width: 4.3,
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
                          "Food", 
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textAlign: TextAlign.left,
                          textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: true),
                          textScaler: TextScaler.linear(1),
                          style: TextStyle(
                            color: Color.fromARGB(255, 0, 0, 0),
                            fontFamily: "Roboto",
                            fontSize: 20,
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
                        width: 50,
                        child: Text.rich(
                          TextSpan(
                            style: TextStyle(
                              color: Color.fromARGB(255, 0, 0, 0),
                              fontFamily: "Times New Roman",
                              fontSize: 20,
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
                                        left: 26.35,
                                        top: -8.15,
                                        child: Container(
                                          height: 4.3,
                                          width: 4.3,
                                          decoration: BoxDecoration(
                                            color: Color.fromARGB(255, 0, 0, 0),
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
                          "Fruit", 
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textAlign: TextAlign.left,
                          textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: true, applyHeightToLastDescent: true),
                          textScaler: TextScaler.linear(1),
                          style: TextStyle(
                            color: Color.fromARGB(255, 0, 0, 0),
                            fontFamily: "Roboto",
                            fontSize: 20,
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
                        width: 75,
                        child: Text.rich(
                          TextSpan(
                            style: TextStyle(
                              color: Color.fromARGB(255, 0, 0, 0),
                              fontFamily: "Times New Roman",
                              fontSize: 20,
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
                                        left: 50.9,
                                        top: -9.1,
                                        child: Container(
                                          height: 5.2,
                                          width: 5.2,
                                          decoration: BoxDecoration(
                                            border: Border.all(color: Color.fromARGB(255, 0, 0, 0), width: 0.9),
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
                          textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: true, applyHeightToLastDescent: true),
                          textScaler: TextScaler.linear(1),
                          style: TextStyle(
                            color: Color.fromARGB(255, 0, 0, 0),
                            fontFamily: "Roboto",
                            fontSize: 20,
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
                        width: 75,
                        child: Text.rich(
                          TextSpan(
                            style: TextStyle(
                              color: Color.fromARGB(255, 0, 0, 0),
                              fontFamily: "Times New Roman",
                              fontSize: 20,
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
                                        left: 50.9,
                                        top: -9.1,
                                        child: Container(
                                          height: 5.2,
                                          width: 5.2,
                                          decoration: BoxDecoration(
                                            border: Border.all(color: Color.fromARGB(255, 0, 0, 0), width: 0.9),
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
                            fontSize: 20,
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
                        width: 50,
                        child: Text.rich(
                          TextSpan(
                            style: TextStyle(
                              color: Color.fromARGB(255, 0, 0, 0),
                              fontFamily: "Times New Roman",
                              fontSize: 20,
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
                                        left: 26.35,
                                        top: -8.15,
                                        child: Container(
                                          height: 4.3,
                                          width: 4.3,
                                          decoration: BoxDecoration(
                                            color: Color.fromARGB(255, 0, 0, 0),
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
                          "Bread", 
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textAlign: TextAlign.left,
                          textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: true, applyHeightToLastDescent: false),
                          textScaler: TextScaler.linear(1),
                          style: TextStyle(
                            color: Color.fromARGB(255, 0, 0, 0),
                            fontFamily: "Roboto",
                            fontSize: 20,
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
