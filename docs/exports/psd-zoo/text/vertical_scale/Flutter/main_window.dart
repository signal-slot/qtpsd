import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 250,
      width: 300,
      child: Stack(
        children: [
          Positioned(
            height: 250,
            left: 0,
            top: 0,
            width: 300,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 250,
              width: 300,
            ),
          ),
          Positioned(
            height: 48,
            left: 100,
            top: 86.6016,
            width: 57,
            child: Transform.translate(
              offset: Offset(0, -33.3984),
              child: Transform.scale(
                alignment: Alignment.topLeft,
                origin: Offset(0, 0),
                scaleX: 0.5,
                scaleY: 1,
                child: Text(
                  "Tall", 
                  overflow: TextOverflow.visible,
                  softWrap: false,
                  textAlign: TextAlign.left,
                  textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
                  textScaler: TextScaler.linear(1),
                  style: TextStyle(
                    color: Color.fromARGB(255, 0, 0, 0),
                    fontFamily: "Roboto",
                    fontSize: 72,
                    fontVariations: [FontVariation.weight(400)],
                    fontWeight: FontWeight.w400,
                    height: 1.75,
                  ),
                ),
              ),
            ),
          ),
        ],
      ),
    );
  }
}
