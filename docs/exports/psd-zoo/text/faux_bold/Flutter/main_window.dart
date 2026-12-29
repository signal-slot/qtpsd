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
            left: 19.5995,
            top: 72.168,
            width: 139,
            child: Text(
              "Faux Bold", 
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
                letterSpacing: 0.801,
                shadows: [
                  Shadow(
                    blurRadius: 0,
                    color: Color.fromARGB(255, 0, 0, 0),
                    offset: Offset(0.255, 0.255),
                  ),
                  Shadow(
                    blurRadius: 0,
                    color: Color.fromARGB(255, 0, 0, 0),
                    offset: Offset(-0.255, 0.255),
                  ),
                  Shadow(
                    blurRadius: 0,
                    color: Color.fromARGB(255, 0, 0, 0),
                    offset: Offset(0.255, -0.255),
                  ),
                  Shadow(
                    blurRadius: 0,
                    color: Color.fromARGB(255, 0, 0, 0),
                    offset: Offset(-0.255, -0.255),
                  ),
                  Shadow(
                    blurRadius: 0,
                    color: Color.fromARGB(255, 0, 0, 0),
                    offset: Offset(0, 0.255),
                  ),
                  Shadow(
                    blurRadius: 0,
                    color: Color.fromARGB(255, 0, 0, 0),
                    offset: Offset(0, -0.255),
                  ),
                  Shadow(
                    blurRadius: 0,
                    color: Color.fromARGB(255, 0, 0, 0),
                    offset: Offset(0.255, 0),
                  ),
                  Shadow(
                    blurRadius: 0,
                    color: Color.fromARGB(255, 0, 0, 0),
                    offset: Offset(-0.255, 0),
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
