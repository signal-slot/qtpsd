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
            height: 120,
            left: 40,
            top: 40,
            width: 120,
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned.fill(
                  child: Image.asset(
                    "assets/images/stroke_outside.png", 
                    fit: BoxFit.contain,
                    height: 120,
                    width: 120,
                  ),
                ),
                Positioned(
                  height: 120,
                  left: 0,
                  top: 0,
                  width: 120,
                  child: Container(
                    decoration: BoxDecoration(
                      borderRadius: BorderRadius.circular(0.001),
                      border: Border.all(
                        color: Color.fromARGB(255, 0, 0, 0),
                        strokeAlign: BorderSide.strokeAlignOutside,
                        width: 4,
                      ),
                    ),
                  ),
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }
}
