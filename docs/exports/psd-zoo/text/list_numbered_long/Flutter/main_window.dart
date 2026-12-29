import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 400,
      width: 300,
      child: Stack(
        children: [
          Positioned(
            height: 400,
            left: 0,
            top: 0,
            width: 300,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 400,
              width: 300,
            ),
          ),
          Positioned(
            height: 312,
            left: 30,
            top: 13.4453,
            width: 113,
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
                        width: 45.7344,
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
                              fontSize: 20,
                              fontVariations: [FontVariation.weight(400)],
                              fontWeight: FontWeight.w400,
                              height: 1.2,
                            ),
                          ),
                        ),
                      ),
                      Expanded(
                        child: Text(
                          "Item 1", 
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
                        width: 45.7344,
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
                              fontSize: 20,
                              fontVariations: [FontVariation.weight(400)],
                              fontWeight: FontWeight.w400,
                              height: 1.2,
                            ),
                          ),
                        ),
                      ),
                      Expanded(
                        child: Text(
                          "Item 2", 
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
                        width: 45.7344,
                        child: Padding(
                          padding: EdgeInsets.only(left: 0),
                          child: Text(
                            '3.', 
                            overflow: TextOverflow.visible,
                            softWrap: false,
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
                      ),
                      Expanded(
                        child: Text(
                          "Item 3", 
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
                        width: 45.7344,
                        child: Padding(
                          padding: EdgeInsets.only(left: 0),
                          child: Text(
                            '4.', 
                            overflow: TextOverflow.visible,
                            softWrap: false,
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
                      ),
                      Expanded(
                        child: Text(
                          "Item 4", 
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
                        width: 45.7344,
                        child: Padding(
                          padding: EdgeInsets.only(left: 0),
                          child: Text(
                            '5.', 
                            overflow: TextOverflow.visible,
                            softWrap: false,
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
                      ),
                      Expanded(
                        child: Text(
                          "Item 5", 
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
                        width: 45.7344,
                        child: Padding(
                          padding: EdgeInsets.only(left: 0),
                          child: Text(
                            '6.', 
                            overflow: TextOverflow.visible,
                            softWrap: false,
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
                      ),
                      Expanded(
                        child: Text(
                          "Item 6", 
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
                        width: 45.7344,
                        child: Padding(
                          padding: EdgeInsets.only(left: 0),
                          child: Text(
                            '7.', 
                            overflow: TextOverflow.visible,
                            softWrap: false,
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
                      ),
                      Expanded(
                        child: Text(
                          "Item 7", 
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
                        width: 45.7344,
                        child: Padding(
                          padding: EdgeInsets.only(left: 0),
                          child: Text(
                            '8.', 
                            overflow: TextOverflow.visible,
                            softWrap: false,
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
                      ),
                      Expanded(
                        child: Text(
                          "Item 8", 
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
                        width: 45.7344,
                        child: Padding(
                          padding: EdgeInsets.only(left: 0),
                          child: Text(
                            '9.', 
                            overflow: TextOverflow.visible,
                            softWrap: false,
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
                      ),
                      Expanded(
                        child: Text(
                          "Item 9", 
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
                        width: 45.7344,
                        child: Padding(
                          padding: EdgeInsets.only(left: 0),
                          child: Text(
                            '10.', 
                            overflow: TextOverflow.visible,
                            softWrap: false,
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
                      ),
                      Expanded(
                        child: Text(
                          "Item 10", 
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
                        width: 45.7344,
                        child: Padding(
                          padding: EdgeInsets.only(left: 0),
                          child: Text(
                            '11.', 
                            overflow: TextOverflow.visible,
                            softWrap: false,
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
                      ),
                      Expanded(
                        child: Text(
                          "Item 11", 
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
                        width: 45.7344,
                        child: Padding(
                          padding: EdgeInsets.only(left: 0),
                          child: Text(
                            '12.', 
                            overflow: TextOverflow.visible,
                            softWrap: false,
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
                      ),
                      Expanded(
                        child: Text(
                          "Item 12", 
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
