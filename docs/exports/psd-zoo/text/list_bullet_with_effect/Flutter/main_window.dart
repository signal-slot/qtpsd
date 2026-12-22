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
            child: Text.rich(
              TextSpan(
                children: [
                  TextSpan(
                    text: "Apples\n",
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
                  TextSpan(
                    text: "Pears\n",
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
                  TextSpan(
                    text: "Plums",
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
                ],
              ),
              overflow: TextOverflow.visible,
              softWrap: false,
              textAlign: TextAlign.left,
              textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
              textScaler: TextScaler.linear(1),
            ),
          ),
        ],
      ),
    );
  }
}
