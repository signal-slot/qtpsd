import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 240,
      width: 320,
      child: Stack(
        children: [
          Container(
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned(
                  height: 240,
                  left: 0,
                  top: 0,
                  width: 320,
                  child: ClipRect(
                    child: Container(
                      color: Color.fromARGB(255, 249, 207, 244),
                      child: Transform.translate(
                        offset: Offset(0, 0),
                        child: OverflowBox(
                          alignment: Alignment.topLeft,
                          maxHeight: 240,
                          maxWidth: 320,
                          minHeight: 240,
                          minWidth: 320,
                          child: Stack(
                            clipBehavior: Clip.none,
                            children: [
                              Positioned(
                                height: 46,
                                left: 40,
                                top: 80,
                                width: 64,
                                child: Image.asset(
                                  "assets/images/qtquick.png", 
                                  fit: BoxFit.contain,
                                  height: 46,
                                  width: 64,
                                ),
                              ),
                              Positioned(
                                height: 48,
                                left: 58,
                                top: 16,
                                width: 36,
                                child: Image.asset(
                                  "assets/images/qtquick_1.png", 
                                  fit: BoxFit.contain,
                                  height: 48,
                                  width: 36,
                                ),
                              ),
                              Positioned(
                                height: 46,
                                left: 40,
                                top: 150,
                                width: 64,
                                child: Image.asset(
                                  "assets/images/7c7c45584dc3695d.png", 
                                  fit: BoxFit.contain,
                                  height: 46,
                                  width: 64,
                                ),
                              ),
                              Positioned(
                                height: 48,
                                left: 150,
                                top: 79,
                                width: 36,
                                child: Image.asset(
                                  "assets/images/slint.png", 
                                  fit: BoxFit.contain,
                                  height: 48,
                                  width: 36,
                                ),
                              ),
                              Positioned(
                                height: 48,
                                left: 150,
                                top: 149,
                                width: 36,
                                child: Image.asset(
                                  "assets/images/55f66e81a5e64db8.png", 
                                  fit: BoxFit.contain,
                                  height: 48,
                                  width: 36,
                                ),
                              ),
                              Positioned(
                                height: 40,
                                left: 240,
                                top: 82,
                                width: 32,
                                child: Image.asset(
                                  "assets/images/flutter.png", 
                                  fit: BoxFit.contain,
                                  height: 40,
                                  width: 32,
                                ),
                              ),
                              Positioned(
                                height: 40,
                                left: 240,
                                top: 152,
                                width: 32,
                                child: Image.asset(
                                  "assets/images/flutter_pixeled.png", 
                                  fit: BoxFit.contain,
                                  height: 40,
                                  width: 32,
                                ),
                              ),
                            ],
                          ),
                        ),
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
