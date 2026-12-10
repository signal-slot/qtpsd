import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 200,
      width: 200,
      child: Stack(
        children: [
          Positioned(
            height: 200,
            left: 0,
            top: 0,
            width: 200,
            child: Image.asset(
              "assets/images/background.png", 
              fit: BoxFit.contain,
              height: 200,
              width: 200,
            ),
          ),
          Positioned(
            height: 200,
            left: 0,
            top: 0,
            width: 200,
            child: Container(
              decoration: BoxDecoration(
                gradient: LinearGradient(
                  begin: Alignment(0, 1),
                  colors: [
                    Color.fromARGB(255, 255, 0, 0),
                    Color.fromARGB(255, 255, 0, 0),
                    Color.fromARGB(255, 255, 0, 0),
                    Color.fromARGB(255, 255, 200, 0),
                    Color.fromARGB(255, 255, 200, 0),
                    Color.fromARGB(255, 0, 180, 0),
                    Color.fromARGB(255, 0, 180, 0),
                    Color.fromARGB(255, 0, 120, 255),
                    Color.fromARGB(255, 0, 120, 255),
                    Color.fromARGB(255, 120, 0, 200),
                  ],
                  end: Alignment(0, -1),
                  stops: [
                    0,
                    2e-05,
                    0.24999,
                    0.25001,
                    0.49999,
                    0.50001,
                    0.74999,
                    0.75001,
                    0.99998,
                    1,
                  ],
                ),
              ),
            ),
          ),
        ],
      ),
    );
  }
}
