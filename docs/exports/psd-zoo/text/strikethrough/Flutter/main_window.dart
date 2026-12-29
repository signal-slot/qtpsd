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
            height: 39,
            left: 20,
            top: 72.168,
            width: 179,
            child: Align(
              alignment: Alignment.topLeft,
              heightFactor: 1,
              widthFactor: 1,
              child: Stack(
                clipBehavior: Clip.none,
                children: [
                  Text(
                    "Strikethrough", 
                    overflow: TextOverflow.visible,
                    softWrap: false,
                    textAlign: TextAlign.left,
                    textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                    textScaler: TextScaler.linear(1),
                    style: TextStyle(
                      color: Color.fromARGB(255, 0, 0, 0),
                      fontFamily: "Roboto",
                      fontSize: 30,
                      fontVariations: [FontVariation.weight(400)],
                      fontWeight: FontWeight.w400,
                      height: 1.75,
                    ),
                  ),
                  Positioned(
                    height: 1.2,
                    left: 0,
                    right: 0,
                    top: 12.232,
                    child: ColoredBox(
                      color: Color.fromARGB(255, 0, 0, 0),
                    ),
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
