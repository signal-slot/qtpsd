import './psd_diamond.dart';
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
                  child: PsdDiamondGradient(
                    angle: 0,
                    center: const Offset(100, 100),
                    extent: 100,
                    lutAsset: "assets/images/diamond_gradient_diamond_lut.png",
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
