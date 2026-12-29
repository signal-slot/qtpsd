import 'dart:ui' as ui;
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
            height: 142,
            left: 29,
            top: 29,
            width: 142,
            child: ImageFiltered(
              imageFilter: ui.ImageFilter.blur(sigmaX: 15, sigmaY: 15, tileMode: TileMode.decal),
              child: Container(
                decoration: BoxDecoration(
                  color: Color.fromARGB(255, 255, 0, 128),
                ),
              ),
            ),
          ),
        ],
      ),
    );
  }
}
