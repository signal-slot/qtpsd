import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 400,
      width: 200,
      child: Stack(
        children: [
          Positioned(
            height: 400,
            left: 0,
            top: 0,
            width: 200,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 400,
              width: 200,
            ),
          ),
          Positioned(
            height: 81.3516,
            left: 91.4688,
            top: 50,
            width: 22.2656,
            child: RotatedBox(
              quarterTurns: 1,
              child: Text(
                "Vertical", 
                overflow: TextOverflow.visible,
                softWrap: false,
                textAlign: TextAlign.left,
                textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                textScaler: TextScaler.linear(1),
                style: TextStyle(
                  color: Color.fromARGB(255, 0, 0, 0),
                  fontFamily: "Roboto",
                  fontSize: 24,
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
