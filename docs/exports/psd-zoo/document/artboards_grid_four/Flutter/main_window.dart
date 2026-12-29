import 'package:flutter/material.dart';

class MainWindow extends StatelessWidget {
  const MainWindow({super.key});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 450,
      width: 450,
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
                      color: Color.fromARGB(255, 255, 255, 255),
                      child: Transform.translate(
                        offset: Offset(0, 0),
                        child: OverflowBox(
                          alignment: Alignment.topLeft,
                          maxHeight: 450,
                          maxWidth: 450,
                          minHeight: 450,
                          minWidth: 450,
                          child: Stack(
                            clipBehavior: Clip.none,
                            children: [
                              Positioned(
                                height: 450,
                                left: 0,
                                top: 0,
                                width: 450,
                                child: Container(
                                  decoration: BoxDecoration(
                                    color: Color.fromARGB(255, 255, 255, 255),
                                  ),
                                ),
                              ),
                              Positioned(
                                height: 102,
                                left: 49,
                                top: 49,
                                width: 102,
                                child: Container(
                                  decoration: BoxDecoration(
                                    color: Color.fromARGB(255, 230, 60, 60),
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
                  left: 250,
                  top: 0,
                  width: 200,
                  child: ClipRect(
                    child: Container(
                      color: Color.fromARGB(255, 255, 255, 255),
                      child: Transform.translate(
                        offset: Offset(-250, 0),
                        child: OverflowBox(
                          alignment: Alignment.topLeft,
                          maxHeight: 450,
                          maxWidth: 450,
                          minHeight: 450,
                          minWidth: 450,
                          child: Stack(
                            clipBehavior: Clip.none,
                            children: [
                              Positioned(
                                height: 102,
                                left: 299,
                                top: 49,
                                width: 102,
                                child: Container(
                                  decoration: BoxDecoration(
                                    color: Color.fromARGB(255, 60, 180, 60),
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
                  left: 0,
                  top: 250,
                  width: 200,
                  child: ClipRect(
                    child: Container(
                      color: Color.fromARGB(255, 255, 255, 255),
                      child: Transform.translate(
                        offset: Offset(0, -250),
                        child: OverflowBox(
                          alignment: Alignment.topLeft,
                          maxHeight: 450,
                          maxWidth: 450,
                          minHeight: 450,
                          minWidth: 450,
                          child: Stack(
                            clipBehavior: Clip.none,
                            children: [
                              Positioned(
                                height: 102,
                                left: 49,
                                top: 299,
                                width: 102,
                                child: Container(
                                  decoration: BoxDecoration(
                                    color: Color.fromARGB(255, 60, 90, 230),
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
                  left: 250,
                  top: 250,
                  width: 200,
                  child: ClipRect(
                    child: Container(
                      color: Color.fromARGB(255, 255, 255, 255),
                      child: Transform.translate(
                        offset: Offset(-250, -250),
                        child: OverflowBox(
                          alignment: Alignment.topLeft,
                          maxHeight: 450,
                          maxWidth: 450,
                          minHeight: 450,
                          minWidth: 450,
                          child: Stack(
                            clipBehavior: Clip.none,
                            children: [
                              Positioned(
                                height: 102,
                                left: 299,
                                top: 299,
                                width: 102,
                                child: Container(
                                  decoration: BoxDecoration(
                                    color: Color.fromARGB(255, 230, 190, 40),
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
