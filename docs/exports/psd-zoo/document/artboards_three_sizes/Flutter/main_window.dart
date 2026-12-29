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
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned(
                  height: 100,
                  left: 0,
                  top: 0,
                  width: 100,
                  child: ClipRect(
                    child: Container(
                      color: Color.fromARGB(255, 255, 255, 255),
                      child: Transform.translate(
                        offset: Offset(0, 0),
                        child: OverflowBox(
                          alignment: Alignment.topLeft,
                          maxHeight: 300,
                          maxWidth: 700,
                          minHeight: 300,
                          minWidth: 700,
                          child: Stack(
                            clipBehavior: Clip.none,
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
                      ),
                    ),
                  ),
                ),
              ],
            ),
          ),
          Container(
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned(
                  height: 200,
                  left: 150,
                  top: 0,
                  width: 200,
                  child: ClipRect(
                    child: Container(
                      color: Color.fromARGB(255, 255, 255, 255),
                      child: Transform.translate(
                        offset: Offset(-150, 0),
                        child: OverflowBox(
                          alignment: Alignment.topLeft,
                          maxHeight: 300,
                          maxWidth: 700,
                          minHeight: 300,
                          minWidth: 700,
                          child: Stack(
                            clipBehavior: Clip.none,
                          ),
                        ),
                      ),
                    ),
                  ),
                ),
              ],
            ),
          ),
          Container(
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned(
                  height: 300,
                  left: 400,
                  top: 0,
                  width: 300,
                  child: ClipRect(
                    child: Container(
                      color: Color.fromARGB(255, 255, 255, 255),
                      child: Transform.translate(
                        offset: Offset(-400, 0),
                        child: OverflowBox(
                          alignment: Alignment.topLeft,
                          maxHeight: 300,
                          maxWidth: 700,
                          minHeight: 300,
                          minWidth: 700,
                          child: Stack(
                            clipBehavior: Clip.none,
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
