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
            height: 181,
            left: 10,
            top: 6.51172,
            width: 283,
            child: Text(
              "This text is fully justified including the last line of each paragraph.", 
              overflow: TextOverflow.visible,
              textAlign: TextAlign.justify,
              textHeightBehavior: TextHeightBehavior(applyHeightToFirstAscent: false, applyHeightToLastDescent: false),
              textScaler: TextScaler.linear(1),
              style: TextStyle(
                color: Color.fromARGB(255, 0, 0, 0),
                fontFamily: "Roboto",
                fontSize: 14,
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
