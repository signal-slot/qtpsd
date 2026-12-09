import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 300,
      width: 700,
      child: Stack(
        children: [
          Container(
            color: Color.fromARGB(255, 255, 255, 255),
            height: 100,
            width: 100,
            child: Stack(
              children: [
                Positioned(
                  height: 300,
                  left: 0,
                  top: 0,
                  width: 700,
                  child: Container(
                    decoration: BoxDecoration(
                      color: Color.fromARGB(255, 255, 255, 255),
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
            ),
          ),
          Container(
            color: Color.fromARGB(255, 255, 255, 255),
            height: 300,
            width: 300,
            child: Stack(
            ),
          ),
        ],
      ),
    );
  }
}
