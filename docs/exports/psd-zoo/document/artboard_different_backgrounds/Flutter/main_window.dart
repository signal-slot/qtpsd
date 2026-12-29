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
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned(
                  height: 200,
                  left: 0,
                  top: 0,
                  width: 200,
                  child: ClipRect(
                    child: Container(
                      color: Color.fromARGB(255, 0, 0, 0),
                      child: Transform.translate(
                        offset: Offset(0, 0),
                        child: OverflowBox(
                          alignment: Alignment.topLeft,
                          maxHeight: 200,
                          maxWidth: 500,
                          minHeight: 200,
                          minWidth: 500,
                          child: Stack(
                            clipBehavior: Clip.none,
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
                  left: 300,
                  top: 0,
                  width: 200,
                  child: ClipRect(
                    child: Container(
                      child: Transform.translate(
                        offset: Offset(-300, 0),
                        child: OverflowBox(
                          alignment: Alignment.topLeft,
                          maxHeight: 200,
                          maxWidth: 500,
                          minHeight: 200,
                          minWidth: 500,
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
