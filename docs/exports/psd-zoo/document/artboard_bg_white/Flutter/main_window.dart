import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 200,
      width: 300,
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
                  width: 300,
                  child: ClipRect(
                    child: Container(
                      color: Color.fromARGB(255, 255, 255, 255),
                      child: Transform.translate(
                        offset: Offset(0, 0),
                        child: OverflowBox(
                          alignment: Alignment.topLeft,
                          maxHeight: 200,
                          maxWidth: 300,
                          minHeight: 200,
                          minWidth: 300,
                          child: Stack(
                            clipBehavior: Clip.none,
                            children: [
                              Positioned(
                                height: 200,
                                left: 0,
                                top: 0,
                                width: 300,
                                child: Container(
                                  decoration: BoxDecoration(
                                    color: Color.fromARGB(255, 255, 255, 255),
                                  ),
                                ),
                              ),
                              Positioned(
                                height: 102,
                                left: 99,
                                top: 49,
                                width: 102,
                                child: Container(
                                  decoration: BoxDecoration(
                                    borderRadius: BorderRadius.circular(50),
                                    color: Color.fromARGB(255, 255, 160, 0),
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
        ],
      ),
    );
  }
}
