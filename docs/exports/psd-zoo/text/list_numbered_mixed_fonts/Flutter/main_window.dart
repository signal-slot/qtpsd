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
            width: 120,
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
                        width: 38.75,
                        child: Padding(
                          padding: EdgeInsets.only(left: 0),
                          child: Text(
                            '1.', 
                            overflow: TextOverflow.visible,
                            softWrap: false,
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
                      ),
                      Expanded(
                        child: Text(
                          "Regular", 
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
                        width: 38.75,
                        child: Padding(
                          padding: EdgeInsets.only(left: 0),
                          child: Text(
                            '2.', 
                            overflow: TextOverflow.visible,
                            softWrap: false,
                            textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: true, applyHeightToLastDescent: true),
                            textScaler: TextScaler.linear(1),
                            style: TextStyle(
                              color: Color.fromARGB(255, 0, 0, 0),
                              fontFamily: "Roboto",
                              fontSize: 24,
                              fontVariations: [FontVariation.weight(700)],
                              fontWeight: FontWeight.w700,
                              height: 1.2,
                            ),
                          ),
                        ),
                      ),
                      Expanded(
                        child: Text(
                          "Bold", 
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textAlign: TextAlign.left,
                          textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: true, applyHeightToLastDescent: true),
                          textScaler: TextScaler.linear(1),
                          style: TextStyle(
                            color: Color.fromARGB(255, 0, 0, 0),
                            fontFamily: "Roboto",
                            fontSize: 24,
                            fontVariations: [FontVariation.weight(700)],
                            fontWeight: FontWeight.w700,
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
                        width: 38.75,
                        child: Padding(
                          padding: EdgeInsets.only(left: 0),
                          child: Text(
                            '3.', 
                            overflow: TextOverflow.visible,
                            softWrap: false,
                            textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: true, applyHeightToLastDescent: false),
                            textScaler: TextScaler.linear(1),
                            style: TextStyle(
                              color: Color.fromARGB(255, 0, 0, 0),
                              fontFamily: "Roboto",
                              fontSize: 24,
                              fontStyle: FontStyle.italic,
                              fontVariations: [FontVariation.weight(400)],
                              fontWeight: FontWeight.w400,
                              height: 1.2,
                            ),
                          ),
                        ),
                      ),
                      Expanded(
                        child: Text(
                          "Italic", 
                          overflow: TextOverflow.visible,
                          softWrap: false,
                          textAlign: TextAlign.left,
                          textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: true, applyHeightToLastDescent: false),
                          textScaler: TextScaler.linear(1),
                          style: TextStyle(
                            color: Color.fromARGB(255, 0, 0, 0),
                            fontFamily: "Roboto",
                            fontSize: 24,
                            fontStyle: FontStyle.italic,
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
