import './qtpsd_pattern.dart';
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
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned.fill(
                  child: QtPsdPattern(
                    asset: "assets/images/pattern_fill_1_pattern.png",
                    filterQuality: FilterQuality.medium,
                    matrix: const <double>[0.3535533906, -0.3535533906, 0, 0, 0.3535533906, 0.3535533906, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1],
                  ),
                ),
                Positioned.fill(
                  child: Container(
                    decoration: BoxDecoration(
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
