import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 200,
      width: 500,
      child: Stack(
        children: [
          Container(
            color: Color.fromARGB(255, 255, 255, 255),
            height: 200,
            width: 200,
            child: Stack(
              children: [
                Positioned(
                  height: 200,
                  left: 0,
                  top: 0,
                  width: 500,
                  child: Container(
                    decoration: BoxDecoration(
                      color: Color.fromARGB(255, 255, 255, 255),
                    ),
                  ),
                ),
                Positioned(
                  height: 122,
                  left: 39,
                  top: 39,
                  width: 122,
                  child: Container(
                    decoration: BoxDecoration(
                      color: Color.fromARGB(255, 255, 80, 80),
                    ),
                  ),
                ),
              ],
            ),
          ),
          Container(
            color: Color.fromARGB(255, 255, 255, 255),
            height: 200,
            width: 200,
            child: Stack(
              children: [
                Positioned(
                  height: 122,
                  left: 339,
                  top: 39,
                  width: 122,
                  child: Container(
                    decoration: BoxDecoration(
                      borderRadius: BorderRadius.circular(60),
                      color: Color.fromARGB(255, 80, 80, 255),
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
