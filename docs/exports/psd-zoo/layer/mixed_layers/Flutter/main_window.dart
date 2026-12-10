import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 300,
      width: 300,
      child: Stack(
        children: [
          Positioned(
            height: 300,
            left: 0,
            top: 0,
            width: 300,
            child: Container(
              decoration: BoxDecoration(
                color: Color.fromARGB(255, 200, 200, 200),
              ),
            ),
          ),
          Positioned(
            height: 32,
            left: 50,
            top: 127.734,
            width: 174,
            child: Text(
              "Foreground Text", 
              overflow: TextOverflow.visible,
              softWrap: false,
              textAlign: TextAlign.left,
              textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
              textScaler: TextScaler.linear(1),
              style: TextStyle(
                color: Color.fromARGB(255, 0, 0, 128),
                fontFamily: "Roboto",
                fontSize: 24,
                fontVariations: [FontVariation.weight(400)],
                fontWeight: FontWeight.w400,
                height: 1.75,
              ),
            ),
          ),
        ],
      ),
    );
  }
}
