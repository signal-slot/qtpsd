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
            height: 122,
            left: 19,
            top: 39,
            width: 162,
            child: Container(
              decoration: BoxDecoration(
                gradient: LinearGradient(
                  begin: Alignment(-1, 0),
                  colors: [
                    Color.fromARGB(255, 0, 80, 200),
                    Color.fromARGB(255, 0, 80, 200),
                    Color.fromARGB(255, 0, 80, 200),
                    Color.fromARGB(255, 255, 255, 255),
                    Color.fromARGB(255, 255, 255, 255),
                    Color.fromARGB(255, 220, 0, 0),
                  ],
                  end: Alignment(1, 0),
                  stops: [
                    0,
                    2e-05,
                    0.49999,
                    0.50001,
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
