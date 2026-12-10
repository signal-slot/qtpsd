import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 200,
      width: 400,
      child: Stack(
        children: [
          Positioned(
            height: 200,
            left: 0,
            top: 0,
            width: 400,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 200,
              width: 400,
            ),
          ),
          Positioned(
            height: 48,
            left: 20,
            top: 66.6016,
            width: 231,
            child: Transform.scale(
              alignment: Alignment.topLeft,
              origin: Offset(0, 33.3984),
              scaleX: 1.5,
              scaleY: 1,
              child: Text(
                "Stretched", 
                overflow: TextOverflow.visible,
                softWrap: false,
                textAlign: TextAlign.left,
                textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                textScaler: TextScaler.linear(1),
                style: TextStyle(
                  color: Color.fromARGB(255, 0, 0, 0),
                  fontFamily: "Roboto",
                  fontSize: 36,
                  fontVariations: [FontVariation.weight(400)],
                  fontWeight: FontWeight.w400,
                  height: 1.75,
                ),
              ),
            ),
          ),
        ],
      ),
    );
  }
}
