import QtQuick
import QtQuick.Shapes

Item {
    height: 200
    width: 200
    Image {
        fillMode: Image.PreserveAspectFit
        height: 200
        source: "images/background.png"
        width: 200
        x: 0
        y: 0
    }
    Item {
        height: 122
        width: 122
        x: 39
        y: 39
        Rectangle {
            color: "#fff0f0f0"
            height: 120
            radius: 60
            width: 120
            x: 0.999998
            y: 0.999998
        }
        Shape {
            height: 122
            width: 122
            x: 0
            y: 0
            ShapePath {
                fillRule: ShapePath.OddEvenFill
                strokeColor: "transparent"
                strokeWidth: 0
                fillGradient: LinearGradient {
                    x1: -12
                    x2: 134
                    y1: 61
                    y2: 61
                    GradientStop {
                        color: "#ffff0000"
                        position: 0
                    }
                    GradientStop {
                        color: "#fffb1116"
                        position: 0.015873
                    }
                    GradientStop {
                        color: "#fff81b23"
                        position: 0.031746
                    }
                    GradientStop {
                        color: "#fff4222c"
                        position: 0.047619
                    }
                    GradientStop {
                        color: "#fff12833"
                        position: 0.0634921
                    }
                    GradientStop {
                        color: "#ffed2d3a"
                        position: 0.0793651
                    }
                    GradientStop {
                        color: "#ffe93140"
                        position: 0.0952381
                    }
                    GradientStop {
                        color: "#ffe63546"
                        position: 0.111111
                    }
                    GradientStop {
                        color: "#ffe2384b"
                        position: 0.126984
                    }
                    GradientStop {
                        color: "#ffdf3b50"
                        position: 0.142857
                    }
                    GradientStop {
                        color: "#ffdb3e55"
                        position: 0.15873
                    }
                    GradientStop {
                        color: "#ffd7415a"
                        position: 0.174603
                    }
                    GradientStop {
                        color: "#ffd3435e"
                        position: 0.190476
                    }
                    GradientStop {
                        color: "#ffd04562"
                        position: 0.206349
                    }
                    GradientStop {
                        color: "#ffcc4666"
                        position: 0.222222
                    }
                    GradientStop {
                        color: "#ffc8486a"
                        position: 0.238095
                    }
                    GradientStop {
                        color: "#ffc5496e"
                        position: 0.253968
                    }
                    GradientStop {
                        color: "#ffc14b72"
                        position: 0.269841
                    }
                    GradientStop {
                        color: "#ffbe4c75"
                        position: 0.285714
                    }
                    GradientStop {
                        color: "#ffba4d79"
                        position: 0.301587
                    }
                    GradientStop {
                        color: "#ffb64e7d"
                        position: 0.31746
                    }
                    GradientStop {
                        color: "#ffb34f80"
                        position: 0.333333
                    }
                    GradientStop {
                        color: "#ffaf5083"
                        position: 0.349206
                    }
                    GradientStop {
                        color: "#ffac5187"
                        position: 0.365079
                    }
                    GradientStop {
                        color: "#ffa8518a"
                        position: 0.380952
                    }
                    GradientStop {
                        color: "#ffa4528d"
                        position: 0.396825
                    }
                    GradientStop {
                        color: "#ffa15291"
                        position: 0.412698
                    }
                    GradientStop {
                        color: "#ff9d5294"
                        position: 0.428571
                    }
                    GradientStop {
                        color: "#ff9a5397"
                        position: 0.444444
                    }
                    GradientStop {
                        color: "#ff96539a"
                        position: 0.460317
                    }
                    GradientStop {
                        color: "#ff92539d"
                        position: 0.47619
                    }
                    GradientStop {
                        color: "#ff8f53a0"
                        position: 0.492063
                    }
                    GradientStop {
                        color: "#ff8a53a4"
                        position: 0.507937
                    }
                    GradientStop {
                        color: "#ff8653a7"
                        position: 0.52381
                    }
                    GradientStop {
                        color: "#ff8353aa"
                        position: 0.539683
                    }
                    GradientStop {
                        color: "#ff7f52ad"
                        position: 0.555556
                    }
                    GradientStop {
                        color: "#ff7b52b0"
                        position: 0.571429
                    }
                    GradientStop {
                        color: "#ff7851b3"
                        position: 0.587302
                    }
                    GradientStop {
                        color: "#ff7451b6"
                        position: 0.603175
                    }
                    GradientStop {
                        color: "#ff7050b9"
                        position: 0.619048
                    }
                    GradientStop {
                        color: "#ff6d4fbc"
                        position: 0.634921
                    }
                    GradientStop {
                        color: "#ff694fbf"
                        position: 0.650794
                    }
                    GradientStop {
                        color: "#ff654ec2"
                        position: 0.666667
                    }
                    GradientStop {
                        color: "#ff614dc5"
                        position: 0.68254
                    }
                    GradientStop {
                        color: "#ff5d4cc8"
                        position: 0.698413
                    }
                    GradientStop {
                        color: "#ff5a4acb"
                        position: 0.714286
                    }
                    GradientStop {
                        color: "#ff5649ce"
                        position: 0.730159
                    }
                    GradientStop {
                        color: "#ff5248d1"
                        position: 0.746032
                    }
                    GradientStop {
                        color: "#ff4e46d4"
                        position: 0.761905
                    }
                    GradientStop {
                        color: "#ff4a44d6"
                        position: 0.777778
                    }
                    GradientStop {
                        color: "#ff4642d9"
                        position: 0.793651
                    }
                    GradientStop {
                        color: "#ff4240dc"
                        position: 0.809524
                    }
                    GradientStop {
                        color: "#ff3e3edf"
                        position: 0.825397
                    }
                    GradientStop {
                        color: "#ff393be3"
                        position: 0.84127
                    }
                    GradientStop {
                        color: "#ff3439e5"
                        position: 0.857143
                    }
                    GradientStop {
                        color: "#ff3036e8"
                        position: 0.873016
                    }
                    GradientStop {
                        color: "#ff2b32eb"
                        position: 0.888889
                    }
                    GradientStop {
                        color: "#ff272fee"
                        position: 0.904762
                    }
                    GradientStop {
                        color: "#ff222bf1"
                        position: 0.920635
                    }
                    GradientStop {
                        color: "#ff1c26f4"
                        position: 0.936508
                    }
                    GradientStop {
                        color: "#ff1720f7"
                        position: 0.952381
                    }
                    GradientStop {
                        color: "#ff1019f9"
                        position: 0.968254
                    }
                    GradientStop {
                        color: "#ff0810fc"
                        position: 0.984127
                    }
                    GradientStop {
                        color: "#ff0000ff"
                        position: 1
                    }
                }
                PathMove {
                    x: -11
                    y: 61
                }
                PathLine {
                    x: -10.9904
                    y: 59.896
                }
                PathLine {
                    x: -10.9618
                    y: 58.7918
                }
                PathLine {
                    x: -10.9144
                    y: 57.6878
                }
                PathLine {
                    x: -10.8484
                    y: 56.5841
                }
                PathLine {
                    x: -10.764
                    y: 55.4812
                }
                PathLine {
                    x: -10.6614
                    y: 54.3793
                }
                PathLine {
                    x: -10.5408
                    y: 53.2787
                }
                PathLine {
                    x: -10.4025
                    y: 52.1798
                }
                PathLine {
                    x: -10.2466
                    y: 51.0828
                }
                PathLine {
                    x: -10.0734
                    y: 49.9881
                }
                PathLine {
                    x: -9.88301
                    y: 48.8959
                }
                PathLine {
                    x: -9.67572
                    y: 47.8066
                }
                PathLine {
                    x: -9.45172
                    y: 46.7204
                }
                PathLine {
                    x: -9.2112
                    y: 45.6377
                }
                PathLine {
                    x: -8.9544
                    y: 44.5588
                }
                PathLine {
                    x: -8.6815
                    y: 43.484
                }
                PathLine {
                    x: -8.39273
                    y: 42.4136
                }
                PathLine {
                    x: -8.08829
                    y: 41.3478
                }
                PathLine {
                    x: -7.76839
                    y: 40.2871
                }
                PathLine {
                    x: -7.43324
                    y: 39.2317
                }
                PathLine {
                    x: -7.08306
                    y: 38.1818
                }
                PathLine {
                    x: -6.71804
                    y: 37.1379
                }
                PathLine {
                    x: -6.33841
                    y: 36.1002
                }
                PathLine {
                    x: -5.94436
                    y: 35.0691
                }
                PathLine {
                    x: -5.53612
                    y: 34.0448
                }
                PathLine {
                    x: -5.11388
                    y: 33.0276
                }
                PathLine {
                    x: -4.67786
                    y: 32.0179
                }
                PathLine {
                    x: -4.22827
                    y: 31.0159
                }
                PathLine {
                    x: -3.76532
                    y: 30.022
                }
                PathLine {
                    x: -3.28922
                    y: 29.0364
                }
                PathLine {
                    x: -2.80017
                    y: 28.0595
                }
                PathLine {
                    x: -2.2984
                    y: 27.0916
                }
                PathLine {
                    x: -1.78409
                    y: 26.1329
                }
                PathLine {
                    x: -1.25748
                    y: 25.1839
                }
                PathLine {
                    x: -0.718757
                    y: 24.2447
                }
                PathLine {
                    x: -0.168142
                    y: 23.3158
                }
                PathLine {
                    x: 0.394158
                    y: 22.3973
                }
                PathLine {
                    x: 0.967933
                    y: 21.4896
                }
                PathLine {
                    x: 1.55297
                    y: 20.5931
                }
                PathLine {
                    x: 2.14907
                    y: 19.708
                }
                PathLine {
                    x: 2.75601
                    y: 18.8345
                }
                PathLine {
                    x: 3.37359
                    y: 17.9732
                }
                PathLine {
                    x: 4.0016
                    y: 17.1241
                }
                PathLine {
                    x: 4.63983
                    y: 16.2877
                }
                PathLine {
                    x: 5.28806
                    y: 15.4643
                }
                PathLine {
                    x: 5.94609
                    y: 14.6541
                }
                PathLine {
                    x: 6.61371
                    y: 13.8574
                }
                PathLine {
                    x: 7.29071
                    y: 13.0747
                }
                PathLine {
                    x: 7.97688
                    y: 12.3061
                }
                PathLine {
                    x: 8.67201
                    y: 11.5519
                }
                PathLine {
                    x: 9.37589
                    y: 10.8126
                }
                PathLine {
                    x: 10.0883
                    y: 10.0883
                }
                PathLine {
                    x: 10.8126
                    y: 9.37589
                }
                PathLine {
                    x: 11.5519
                    y: 8.67201
                }
                PathLine {
                    x: 12.3061
                    y: 7.97688
                }
                PathLine {
                    x: 13.0747
                    y: 7.29071
                }
                PathLine {
                    x: 13.8574
                    y: 6.61371
                }
                PathLine {
                    x: 14.6541
                    y: 5.94609
                }
                PathLine {
                    x: 15.4643
                    y: 5.28806
                }
                PathLine {
                    x: 16.2877
                    y: 4.63983
                }
                PathLine {
                    x: 17.1241
                    y: 4.0016
                }
                PathLine {
                    x: 17.9732
                    y: 3.37359
                }
                PathLine {
                    x: 18.8345
                    y: 2.75601
                }
                PathLine {
                    x: 19.708
                    y: 2.14907
                }
                PathLine {
                    x: 20.5931
                    y: 1.55297
                }
                PathLine {
                    x: 21.4896
                    y: 0.967933
                }
                PathLine {
                    x: 22.3973
                    y: 0.394158
                }
                PathLine {
                    x: 23.3158
                    y: -0.168142
                }
                PathLine {
                    x: 24.2447
                    y: -0.718757
                }
                PathLine {
                    x: 25.1839
                    y: -1.25748
                }
                PathLine {
                    x: 26.1329
                    y: -1.78409
                }
                PathLine {
                    x: 27.0916
                    y: -2.2984
                }
                PathLine {
                    x: 28.0595
                    y: -2.80017
                }
                PathLine {
                    x: 29.0364
                    y: -3.28922
                }
                PathLine {
                    x: 30.022
                    y: -3.76532
                }
                PathLine {
                    x: 31.0159
                    y: -4.22827
                }
                PathLine {
                    x: 32.0179
                    y: -4.67786
                }
                PathLine {
                    x: 33.0276
                    y: -5.11388
                }
                PathLine {
                    x: 34.0448
                    y: -5.53612
                }
                PathLine {
                    x: 35.0691
                    y: -5.94436
                }
                PathLine {
                    x: 36.1002
                    y: -6.33841
                }
                PathLine {
                    x: 37.1379
                    y: -6.71804
                }
                PathLine {
                    x: 38.1818
                    y: -7.08306
                }
                PathLine {
                    x: 39.2317
                    y: -7.43324
                }
                PathLine {
                    x: 40.2871
                    y: -7.76839
                }
                PathLine {
                    x: 41.3478
                    y: -8.08829
                }
                PathLine {
                    x: 42.4136
                    y: -8.39273
                }
                PathLine {
                    x: 43.484
                    y: -8.6815
                }
                PathLine {
                    x: 44.5588
                    y: -8.9544
                }
                PathLine {
                    x: 45.6377
                    y: -9.2112
                }
                PathLine {
                    x: 46.7204
                    y: -9.45172
                }
                PathLine {
                    x: 47.8066
                    y: -9.67572
                }
                PathLine {
                    x: 48.8959
                    y: -9.88301
                }
                PathLine {
                    x: 49.9881
                    y: -10.0734
                }
                PathLine {
                    x: 51.0828
                    y: -10.2466
                }
                PathLine {
                    x: 52.1798
                    y: -10.4025
                }
                PathLine {
                    x: 53.2787
                    y: -10.5408
                }
                PathLine {
                    x: 54.3793
                    y: -10.6614
                }
                PathLine {
                    x: 55.4812
                    y: -10.764
                }
                PathLine {
                    x: 56.5841
                    y: -10.8484
                }
                PathLine {
                    x: 57.6878
                    y: -10.9144
                }
                PathLine {
                    x: 58.7918
                    y: -10.9618
                }
                PathLine {
                    x: 59.896
                    y: -10.9904
                }
                PathLine {
                    x: 61
                    y: -11
                }
                PathLine {
                    x: 62.104
                    y: -10.9904
                }
                PathLine {
                    x: 63.2082
                    y: -10.9618
                }
                PathLine {
                    x: 64.3122
                    y: -10.9144
                }
                PathLine {
                    x: 65.4159
                    y: -10.8484
                }
                PathLine {
                    x: 66.5188
                    y: -10.764
                }
                PathLine {
                    x: 67.6207
                    y: -10.6614
                }
                PathLine {
                    x: 68.7213
                    y: -10.5408
                }
                PathLine {
                    x: 69.8202
                    y: -10.4025
                }
                PathLine {
                    x: 70.9172
                    y: -10.2466
                }
                PathLine {
                    x: 72.0119
                    y: -10.0734
                }
                PathLine {
                    x: 73.1041
                    y: -9.88301
                }
                PathLine {
                    x: 74.1934
                    y: -9.67572
                }
                PathLine {
                    x: 75.2796
                    y: -9.45172
                }
                PathLine {
                    x: 76.3623
                    y: -9.2112
                }
                PathLine {
                    x: 77.4412
                    y: -8.9544
                }
                PathLine {
                    x: 78.516
                    y: -8.6815
                }
                PathLine {
                    x: 79.5864
                    y: -8.39273
                }
                PathLine {
                    x: 80.6522
                    y: -8.08829
                }
                PathLine {
                    x: 81.7129
                    y: -7.76839
                }
                PathLine {
                    x: 82.7683
                    y: -7.43324
                }
                PathLine {
                    x: 83.8182
                    y: -7.08306
                }
                PathLine {
                    x: 84.8621
                    y: -6.71804
                }
                PathLine {
                    x: 85.8998
                    y: -6.33841
                }
                PathLine {
                    x: 86.9309
                    y: -5.94436
                }
                PathLine {
                    x: 87.9552
                    y: -5.53612
                }
                PathLine {
                    x: 88.9724
                    y: -5.11388
                }
                PathLine {
                    x: 89.9821
                    y: -4.67786
                }
                PathLine {
                    x: 90.9841
                    y: -4.22827
                }
                PathLine {
                    x: 91.978
                    y: -3.76532
                }
                PathLine {
                    x: 92.9636
                    y: -3.28922
                }
                PathLine {
                    x: 93.9405
                    y: -2.80017
                }
                PathLine {
                    x: 94.9084
                    y: -2.2984
                }
                PathLine {
                    x: 95.8671
                    y: -1.78409
                }
                PathLine {
                    x: 96.8161
                    y: -1.25748
                }
                PathLine {
                    x: 97.7553
                    y: -0.718757
                }
                PathLine {
                    x: 98.6842
                    y: -0.168142
                }
                PathLine {
                    x: 99.6027
                    y: 0.394158
                }
                PathLine {
                    x: 100.51
                    y: 0.967933
                }
                PathLine {
                    x: 101.407
                    y: 1.55297
                }
                PathLine {
                    x: 102.292
                    y: 2.14907
                }
                PathLine {
                    x: 103.165
                    y: 2.75601
                }
                PathLine {
                    x: 104.027
                    y: 3.37359
                }
                PathLine {
                    x: 104.876
                    y: 4.0016
                }
                PathLine {
                    x: 105.712
                    y: 4.63983
                }
                PathLine {
                    x: 106.536
                    y: 5.28806
                }
                PathLine {
                    x: 107.346
                    y: 5.94609
                }
                PathLine {
                    x: 108.143
                    y: 6.61371
                }
                PathLine {
                    x: 108.925
                    y: 7.29071
                }
                PathLine {
                    x: 109.694
                    y: 7.97688
                }
                PathLine {
                    x: 110.448
                    y: 8.67201
                }
                PathLine {
                    x: 111.187
                    y: 9.37589
                }
                PathLine {
                    x: 111.912
                    y: 10.0883
                }
                PathLine {
                    x: 112.624
                    y: 10.8126
                }
                PathLine {
                    x: 113.328
                    y: 11.5519
                }
                PathLine {
                    x: 114.023
                    y: 12.3061
                }
                PathLine {
                    x: 114.709
                    y: 13.0747
                }
                PathLine {
                    x: 115.386
                    y: 13.8574
                }
                PathLine {
                    x: 116.054
                    y: 14.6541
                }
                PathLine {
                    x: 116.712
                    y: 15.4643
                }
                PathLine {
                    x: 117.36
                    y: 16.2877
                }
                PathLine {
                    x: 117.998
                    y: 17.1241
                }
                PathLine {
                    x: 118.626
                    y: 17.9732
                }
                PathLine {
                    x: 119.244
                    y: 18.8345
                }
                PathLine {
                    x: 119.851
                    y: 19.708
                }
                PathLine {
                    x: 120.447
                    y: 20.5931
                }
                PathLine {
                    x: 121.032
                    y: 21.4896
                }
                PathLine {
                    x: 121.606
                    y: 22.3973
                }
                PathLine {
                    x: 122.168
                    y: 23.3158
                }
                PathLine {
                    x: 122.719
                    y: 24.2447
                }
                PathLine {
                    x: 123.257
                    y: 25.1839
                }
                PathLine {
                    x: 123.784
                    y: 26.1329
                }
                PathLine {
                    x: 124.298
                    y: 27.0916
                }
                PathLine {
                    x: 124.8
                    y: 28.0595
                }
                PathLine {
                    x: 125.289
                    y: 29.0364
                }
                PathLine {
                    x: 125.765
                    y: 30.022
                }
                PathLine {
                    x: 126.228
                    y: 31.0159
                }
                PathLine {
                    x: 126.678
                    y: 32.0179
                }
                PathLine {
                    x: 127.114
                    y: 33.0276
                }
                PathLine {
                    x: 127.536
                    y: 34.0448
                }
                PathLine {
                    x: 127.944
                    y: 35.0691
                }
                PathLine {
                    x: 128.338
                    y: 36.1002
                }
                PathLine {
                    x: 128.718
                    y: 37.1379
                }
                PathLine {
                    x: 129.083
                    y: 38.1818
                }
                PathLine {
                    x: 129.433
                    y: 39.2317
                }
                PathLine {
                    x: 129.768
                    y: 40.2871
                }
                PathLine {
                    x: 130.088
                    y: 41.3478
                }
                PathLine {
                    x: 130.393
                    y: 42.4136
                }
                PathLine {
                    x: 130.682
                    y: 43.484
                }
                PathLine {
                    x: 130.954
                    y: 44.5588
                }
                PathLine {
                    x: 131.211
                    y: 45.6377
                }
                PathLine {
                    x: 131.452
                    y: 46.7204
                }
                PathLine {
                    x: 131.676
                    y: 47.8066
                }
                PathLine {
                    x: 131.883
                    y: 48.8959
                }
                PathLine {
                    x: 132.073
                    y: 49.9881
                }
                PathLine {
                    x: 132.247
                    y: 51.0828
                }
                PathLine {
                    x: 132.402
                    y: 52.1798
                }
                PathLine {
                    x: 132.541
                    y: 53.2787
                }
                PathLine {
                    x: 132.661
                    y: 54.3793
                }
                PathLine {
                    x: 132.764
                    y: 55.4812
                }
                PathLine {
                    x: 132.848
                    y: 56.5841
                }
                PathLine {
                    x: 132.914
                    y: 57.6878
                }
                PathLine {
                    x: 132.962
                    y: 58.7918
                }
                PathLine {
                    x: 132.99
                    y: 59.896
                }
                PathLine {
                    x: 133
                    y: 61
                }
                PathLine {
                    x: 132.99
                    y: 62.104
                }
                PathLine {
                    x: 132.962
                    y: 63.2082
                }
                PathLine {
                    x: 132.914
                    y: 64.3122
                }
                PathLine {
                    x: 132.848
                    y: 65.4159
                }
                PathLine {
                    x: 132.764
                    y: 66.5188
                }
                PathLine {
                    x: 132.661
                    y: 67.6207
                }
                PathLine {
                    x: 132.541
                    y: 68.7213
                }
                PathLine {
                    x: 132.402
                    y: 69.8202
                }
                PathLine {
                    x: 132.247
                    y: 70.9172
                }
                PathLine {
                    x: 132.073
                    y: 72.0119
                }
                PathLine {
                    x: 131.883
                    y: 73.1041
                }
                PathLine {
                    x: 131.676
                    y: 74.1934
                }
                PathLine {
                    x: 131.452
                    y: 75.2796
                }
                PathLine {
                    x: 131.211
                    y: 76.3623
                }
                PathLine {
                    x: 130.954
                    y: 77.4412
                }
                PathLine {
                    x: 130.682
                    y: 78.516
                }
                PathLine {
                    x: 130.393
                    y: 79.5864
                }
                PathLine {
                    x: 130.088
                    y: 80.6522
                }
                PathLine {
                    x: 129.768
                    y: 81.7129
                }
                PathLine {
                    x: 129.433
                    y: 82.7683
                }
                PathLine {
                    x: 129.083
                    y: 83.8182
                }
                PathLine {
                    x: 128.718
                    y: 84.8621
                }
                PathLine {
                    x: 128.338
                    y: 85.8998
                }
                PathLine {
                    x: 127.944
                    y: 86.9309
                }
                PathLine {
                    x: 127.536
                    y: 87.9552
                }
                PathLine {
                    x: 127.114
                    y: 88.9724
                }
                PathLine {
                    x: 126.678
                    y: 89.9821
                }
                PathLine {
                    x: 126.228
                    y: 90.9841
                }
                PathLine {
                    x: 125.765
                    y: 91.978
                }
                PathLine {
                    x: 125.289
                    y: 92.9636
                }
                PathLine {
                    x: 124.8
                    y: 93.9405
                }
                PathLine {
                    x: 124.298
                    y: 94.9084
                }
                PathLine {
                    x: 123.784
                    y: 95.8671
                }
                PathLine {
                    x: 123.257
                    y: 96.8161
                }
                PathLine {
                    x: 122.719
                    y: 97.7553
                }
                PathLine {
                    x: 122.168
                    y: 98.6842
                }
                PathLine {
                    x: 121.606
                    y: 99.6027
                }
                PathLine {
                    x: 121.032
                    y: 100.51
                }
                PathLine {
                    x: 120.447
                    y: 101.407
                }
                PathLine {
                    x: 119.851
                    y: 102.292
                }
                PathLine {
                    x: 119.244
                    y: 103.165
                }
                PathLine {
                    x: 118.626
                    y: 104.027
                }
                PathLine {
                    x: 117.998
                    y: 104.876
                }
                PathLine {
                    x: 117.36
                    y: 105.712
                }
                PathLine {
                    x: 116.712
                    y: 106.536
                }
                PathLine {
                    x: 116.054
                    y: 107.346
                }
                PathLine {
                    x: 115.386
                    y: 108.143
                }
                PathLine {
                    x: 114.709
                    y: 108.925
                }
                PathLine {
                    x: 114.023
                    y: 109.694
                }
                PathLine {
                    x: 113.328
                    y: 110.448
                }
                PathLine {
                    x: 112.624
                    y: 111.187
                }
                PathLine {
                    x: 111.912
                    y: 111.912
                }
                PathLine {
                    x: 111.187
                    y: 112.624
                }
                PathLine {
                    x: 110.448
                    y: 113.328
                }
                PathLine {
                    x: 109.694
                    y: 114.023
                }
                PathLine {
                    x: 108.925
                    y: 114.709
                }
                PathLine {
                    x: 108.143
                    y: 115.386
                }
                PathLine {
                    x: 107.346
                    y: 116.054
                }
                PathLine {
                    x: 106.536
                    y: 116.712
                }
                PathLine {
                    x: 105.712
                    y: 117.36
                }
                PathLine {
                    x: 104.876
                    y: 117.998
                }
                PathLine {
                    x: 104.027
                    y: 118.626
                }
                PathLine {
                    x: 103.165
                    y: 119.244
                }
                PathLine {
                    x: 102.292
                    y: 119.851
                }
                PathLine {
                    x: 101.407
                    y: 120.447
                }
                PathLine {
                    x: 100.51
                    y: 121.032
                }
                PathLine {
                    x: 99.6027
                    y: 121.606
                }
                PathLine {
                    x: 98.6842
                    y: 122.168
                }
                PathLine {
                    x: 97.7553
                    y: 122.719
                }
                PathLine {
                    x: 96.8161
                    y: 123.257
                }
                PathLine {
                    x: 95.8671
                    y: 123.784
                }
                PathLine {
                    x: 94.9084
                    y: 124.298
                }
                PathLine {
                    x: 93.9405
                    y: 124.8
                }
                PathLine {
                    x: 92.9636
                    y: 125.289
                }
                PathLine {
                    x: 91.978
                    y: 125.765
                }
                PathLine {
                    x: 90.9841
                    y: 126.228
                }
                PathLine {
                    x: 89.9821
                    y: 126.678
                }
                PathLine {
                    x: 88.9724
                    y: 127.114
                }
                PathLine {
                    x: 87.9552
                    y: 127.536
                }
                PathLine {
                    x: 86.9309
                    y: 127.944
                }
                PathLine {
                    x: 85.8998
                    y: 128.338
                }
                PathLine {
                    x: 84.8621
                    y: 128.718
                }
                PathLine {
                    x: 83.8182
                    y: 129.083
                }
                PathLine {
                    x: 82.7683
                    y: 129.433
                }
                PathLine {
                    x: 81.7129
                    y: 129.768
                }
                PathLine {
                    x: 80.6522
                    y: 130.088
                }
                PathLine {
                    x: 79.5864
                    y: 130.393
                }
                PathLine {
                    x: 78.516
                    y: 130.682
                }
                PathLine {
                    x: 77.4412
                    y: 130.954
                }
                PathLine {
                    x: 76.3623
                    y: 131.211
                }
                PathLine {
                    x: 75.2796
                    y: 131.452
                }
                PathLine {
                    x: 74.1934
                    y: 131.676
                }
                PathLine {
                    x: 73.1041
                    y: 131.883
                }
                PathLine {
                    x: 72.0119
                    y: 132.073
                }
                PathLine {
                    x: 70.9172
                    y: 132.247
                }
                PathLine {
                    x: 69.8202
                    y: 132.402
                }
                PathLine {
                    x: 68.7213
                    y: 132.541
                }
                PathLine {
                    x: 67.6207
                    y: 132.661
                }
                PathLine {
                    x: 66.5188
                    y: 132.764
                }
                PathLine {
                    x: 65.4159
                    y: 132.848
                }
                PathLine {
                    x: 64.3122
                    y: 132.914
                }
                PathLine {
                    x: 63.2082
                    y: 132.962
                }
                PathLine {
                    x: 62.104
                    y: 132.99
                }
                PathLine {
                    x: 61
                    y: 133
                }
                PathLine {
                    x: 59.896
                    y: 132.99
                }
                PathLine {
                    x: 58.7918
                    y: 132.962
                }
                PathLine {
                    x: 57.6878
                    y: 132.914
                }
                PathLine {
                    x: 56.5841
                    y: 132.848
                }
                PathLine {
                    x: 55.4812
                    y: 132.764
                }
                PathLine {
                    x: 54.3793
                    y: 132.661
                }
                PathLine {
                    x: 53.2787
                    y: 132.541
                }
                PathLine {
                    x: 52.1798
                    y: 132.402
                }
                PathLine {
                    x: 51.0828
                    y: 132.247
                }
                PathLine {
                    x: 49.9881
                    y: 132.073
                }
                PathLine {
                    x: 48.8959
                    y: 131.883
                }
                PathLine {
                    x: 47.8066
                    y: 131.676
                }
                PathLine {
                    x: 46.7204
                    y: 131.452
                }
                PathLine {
                    x: 45.6377
                    y: 131.211
                }
                PathLine {
                    x: 44.5588
                    y: 130.954
                }
                PathLine {
                    x: 43.484
                    y: 130.682
                }
                PathLine {
                    x: 42.4136
                    y: 130.393
                }
                PathLine {
                    x: 41.3478
                    y: 130.088
                }
                PathLine {
                    x: 40.2871
                    y: 129.768
                }
                PathLine {
                    x: 39.2317
                    y: 129.433
                }
                PathLine {
                    x: 38.1818
                    y: 129.083
                }
                PathLine {
                    x: 37.1379
                    y: 128.718
                }
                PathLine {
                    x: 36.1002
                    y: 128.338
                }
                PathLine {
                    x: 35.0691
                    y: 127.944
                }
                PathLine {
                    x: 34.0448
                    y: 127.536
                }
                PathLine {
                    x: 33.0276
                    y: 127.114
                }
                PathLine {
                    x: 32.0179
                    y: 126.678
                }
                PathLine {
                    x: 31.0159
                    y: 126.228
                }
                PathLine {
                    x: 30.022
                    y: 125.765
                }
                PathLine {
                    x: 29.0364
                    y: 125.289
                }
                PathLine {
                    x: 28.0595
                    y: 124.8
                }
                PathLine {
                    x: 27.0916
                    y: 124.298
                }
                PathLine {
                    x: 26.1329
                    y: 123.784
                }
                PathLine {
                    x: 25.1839
                    y: 123.257
                }
                PathLine {
                    x: 24.2447
                    y: 122.719
                }
                PathLine {
                    x: 23.3158
                    y: 122.168
                }
                PathLine {
                    x: 22.3973
                    y: 121.606
                }
                PathLine {
                    x: 21.4896
                    y: 121.032
                }
                PathLine {
                    x: 20.5931
                    y: 120.447
                }
                PathLine {
                    x: 19.708
                    y: 119.851
                }
                PathLine {
                    x: 18.8345
                    y: 119.244
                }
                PathLine {
                    x: 17.9732
                    y: 118.626
                }
                PathLine {
                    x: 17.1241
                    y: 117.998
                }
                PathLine {
                    x: 16.2877
                    y: 117.36
                }
                PathLine {
                    x: 15.4643
                    y: 116.712
                }
                PathLine {
                    x: 14.6541
                    y: 116.054
                }
                PathLine {
                    x: 13.8574
                    y: 115.386
                }
                PathLine {
                    x: 13.0747
                    y: 114.709
                }
                PathLine {
                    x: 12.3061
                    y: 114.023
                }
                PathLine {
                    x: 11.5519
                    y: 113.328
                }
                PathLine {
                    x: 10.8126
                    y: 112.624
                }
                PathLine {
                    x: 10.0883
                    y: 111.912
                }
                PathLine {
                    x: 9.37589
                    y: 111.187
                }
                PathLine {
                    x: 8.67201
                    y: 110.448
                }
                PathLine {
                    x: 7.97688
                    y: 109.694
                }
                PathLine {
                    x: 7.29071
                    y: 108.925
                }
                PathLine {
                    x: 6.61371
                    y: 108.143
                }
                PathLine {
                    x: 5.94609
                    y: 107.346
                }
                PathLine {
                    x: 5.28806
                    y: 106.536
                }
                PathLine {
                    x: 4.63983
                    y: 105.712
                }
                PathLine {
                    x: 4.0016
                    y: 104.876
                }
                PathLine {
                    x: 3.37359
                    y: 104.027
                }
                PathLine {
                    x: 2.75601
                    y: 103.165
                }
                PathLine {
                    x: 2.14907
                    y: 102.292
                }
                PathLine {
                    x: 1.55297
                    y: 101.407
                }
                PathLine {
                    x: 0.967933
                    y: 100.51
                }
                PathLine {
                    x: 0.394158
                    y: 99.6027
                }
                PathLine {
                    x: -0.168142
                    y: 98.6842
                }
                PathLine {
                    x: -0.718757
                    y: 97.7553
                }
                PathLine {
                    x: -1.25748
                    y: 96.8161
                }
                PathLine {
                    x: -1.78409
                    y: 95.8671
                }
                PathLine {
                    x: -2.2984
                    y: 94.9084
                }
                PathLine {
                    x: -2.80017
                    y: 93.9405
                }
                PathLine {
                    x: -3.28922
                    y: 92.9636
                }
                PathLine {
                    x: -3.76532
                    y: 91.978
                }
                PathLine {
                    x: -4.22827
                    y: 90.9841
                }
                PathLine {
                    x: -4.67786
                    y: 89.9821
                }
                PathLine {
                    x: -5.11388
                    y: 88.9724
                }
                PathLine {
                    x: -5.53612
                    y: 87.9552
                }
                PathLine {
                    x: -5.94436
                    y: 86.9309
                }
                PathLine {
                    x: -6.33841
                    y: 85.8998
                }
                PathLine {
                    x: -6.71804
                    y: 84.8621
                }
                PathLine {
                    x: -7.08306
                    y: 83.8182
                }
                PathLine {
                    x: -7.43324
                    y: 82.7683
                }
                PathLine {
                    x: -7.76839
                    y: 81.7129
                }
                PathLine {
                    x: -8.08829
                    y: 80.6522
                }
                PathLine {
                    x: -8.39273
                    y: 79.5864
                }
                PathLine {
                    x: -8.6815
                    y: 78.516
                }
                PathLine {
                    x: -8.9544
                    y: 77.4412
                }
                PathLine {
                    x: -9.2112
                    y: 76.3623
                }
                PathLine {
                    x: -9.45172
                    y: 75.2796
                }
                PathLine {
                    x: -9.67572
                    y: 74.1934
                }
                PathLine {
                    x: -9.88301
                    y: 73.1041
                }
                PathLine {
                    x: -10.0734
                    y: 72.0119
                }
                PathLine {
                    x: -10.2466
                    y: 70.9172
                }
                PathLine {
                    x: -10.4025
                    y: 69.8202
                }
                PathLine {
                    x: -10.5408
                    y: 68.7213
                }
                PathLine {
                    x: -10.6614
                    y: 67.6207
                }
                PathLine {
                    x: -10.764
                    y: 66.5188
                }
                PathLine {
                    x: -10.8484
                    y: 65.4159
                }
                PathLine {
                    x: -10.9144
                    y: 64.3122
                }
                PathLine {
                    x: -10.9618
                    y: 63.2082
                }
                PathLine {
                    x: -10.9904
                    y: 62.104
                }
                PathLine {
                    x: -11
                    y: 61
                }
                PathMove {
                    x: 0.999998
                    y: 61
                }
                PathLine {
                    x: 1.02156
                    y: 59.3755
                }
                PathLine {
                    x: 1.0859
                    y: 57.7616
                }
                PathLine {
                    x: 1.19247
                    y: 56.1589
                }
                PathLine {
                    x: 1.34072
                    y: 54.568
                }
                PathLine {
                    x: 1.5301
                    y: 52.9893
                }
                PathLine {
                    x: 1.76009
                    y: 51.4235
                }
                PathLine {
                    x: 2.03012
                    y: 49.8711
                }
                PathLine {
                    x: 2.33966
                    y: 48.3326
                }
                PathLine {
                    x: 2.68816
                    y: 46.8086
                }
                PathLine {
                    x: 3.07507
                    y: 45.2996
                }
                PathLine {
                    x: 3.49986
                    y: 43.8062
                }
                PathLine {
                    x: 3.96198
                    y: 42.3288
                }
                PathLine {
                    x: 4.46089
                    y: 40.8682
                }
                PathLine {
                    x: 4.99603
                    y: 39.4247
                }
                PathLine {
                    x: 5.56687
                    y: 37.9989
                }
                PathLine {
                    x: 6.17286
                    y: 36.5914
                }
                PathLine {
                    x: 6.81346
                    y: 35.2028
                }
                PathLine {
                    x: 7.48813
                    y: 33.8335
                }
                PathLine {
                    x: 8.19631
                    y: 32.4841
                }
                PathLine {
                    x: 8.93747
                    y: 31.1552
                }
                PathLine {
                    x: 9.71106
                    y: 29.8473
                }
                PathLine {
                    x: 10.5165
                    y: 28.5609
                }
                PathLine {
                    x: 11.3534
                    y: 27.2966
                }
                PathLine {
                    x: 12.221
                    y: 26.055
                }
                PathLine {
                    x: 13.1188
                    y: 24.8365
                }
                PathLine {
                    x: 14.0464
                    y: 23.6418
                }
                PathLine {
                    x: 15.0032
                    y: 22.4713
                }
                PathLine {
                    x: 15.9885
                    y: 21.3256
                }
                PathLine {
                    x: 17.002
                    y: 20.2053
                }
                PathLine {
                    x: 18.0429
                    y: 19.1109
                }
                PathLine {
                    x: 19.1109
                    y: 18.0429
                }
                PathLine {
                    x: 20.2053
                    y: 17.002
                }
                PathLine {
                    x: 21.3256
                    y: 15.9885
                }
                PathLine {
                    x: 22.4713
                    y: 15.0032
                }
                PathLine {
                    x: 23.6418
                    y: 14.0464
                }
                PathLine {
                    x: 24.8365
                    y: 13.1188
                }
                PathLine {
                    x: 26.055
                    y: 12.221
                }
                PathLine {
                    x: 27.2966
                    y: 11.3534
                }
                PathLine {
                    x: 28.5609
                    y: 10.5165
                }
                PathLine {
                    x: 29.8473
                    y: 9.71106
                }
                PathLine {
                    x: 31.1552
                    y: 8.93747
                }
                PathLine {
                    x: 32.4841
                    y: 8.19631
                }
                PathLine {
                    x: 33.8335
                    y: 7.48813
                }
                PathLine {
                    x: 35.2028
                    y: 6.81346
                }
                PathLine {
                    x: 36.5914
                    y: 6.17286
                }
                PathLine {
                    x: 37.9989
                    y: 5.56687
                }
                PathLine {
                    x: 39.4247
                    y: 4.99603
                }
                PathLine {
                    x: 40.8682
                    y: 4.46089
                }
                PathLine {
                    x: 42.3288
                    y: 3.96198
                }
                PathLine {
                    x: 43.8062
                    y: 3.49986
                }
                PathLine {
                    x: 45.2996
                    y: 3.07507
                }
                PathLine {
                    x: 46.8086
                    y: 2.68816
                }
                PathLine {
                    x: 48.3326
                    y: 2.33966
                }
                PathLine {
                    x: 49.8711
                    y: 2.03012
                }
                PathLine {
                    x: 51.4235
                    y: 1.76009
                }
                PathLine {
                    x: 52.9893
                    y: 1.5301
                }
                PathLine {
                    x: 54.568
                    y: 1.34072
                }
                PathLine {
                    x: 56.1589
                    y: 1.19247
                }
                PathLine {
                    x: 57.7616
                    y: 1.0859
                }
                PathLine {
                    x: 59.3755
                    y: 1.02156
                }
                PathLine {
                    x: 61
                    y: 0.999998
                }
                PathLine {
                    x: 62.6245
                    y: 1.02156
                }
                PathLine {
                    x: 64.2384
                    y: 1.0859
                }
                PathLine {
                    x: 65.8411
                    y: 1.19247
                }
                PathLine {
                    x: 67.432
                    y: 1.34072
                }
                PathLine {
                    x: 69.0107
                    y: 1.5301
                }
                PathLine {
                    x: 70.5765
                    y: 1.76009
                }
                PathLine {
                    x: 72.1289
                    y: 2.03012
                }
                PathLine {
                    x: 73.6674
                    y: 2.33966
                }
                PathLine {
                    x: 75.1914
                    y: 2.68816
                }
                PathLine {
                    x: 76.7004
                    y: 3.07507
                }
                PathLine {
                    x: 78.1938
                    y: 3.49986
                }
                PathLine {
                    x: 79.6712
                    y: 3.96198
                }
                PathLine {
                    x: 81.1318
                    y: 4.46089
                }
                PathLine {
                    x: 82.5753
                    y: 4.99603
                }
                PathLine {
                    x: 84.0011
                    y: 5.56687
                }
                PathLine {
                    x: 85.4086
                    y: 6.17286
                }
                PathLine {
                    x: 86.7972
                    y: 6.81346
                }
                PathLine {
                    x: 88.1665
                    y: 7.48813
                }
                PathLine {
                    x: 89.5159
                    y: 8.19631
                }
                PathLine {
                    x: 90.8448
                    y: 8.93747
                }
                PathLine {
                    x: 92.1527
                    y: 9.71106
                }
                PathLine {
                    x: 93.4391
                    y: 10.5165
                }
                PathLine {
                    x: 94.7034
                    y: 11.3534
                }
                PathLine {
                    x: 95.945
                    y: 12.221
                }
                PathLine {
                    x: 97.1635
                    y: 13.1188
                }
                PathLine {
                    x: 98.3582
                    y: 14.0464
                }
                PathLine {
                    x: 99.5287
                    y: 15.0032
                }
                PathLine {
                    x: 100.674
                    y: 15.9885
                }
                PathLine {
                    x: 101.795
                    y: 17.002
                }
                PathLine {
                    x: 102.889
                    y: 18.0429
                }
                PathLine {
                    x: 103.957
                    y: 19.1109
                }
                PathLine {
                    x: 104.998
                    y: 20.2053
                }
                PathLine {
                    x: 106.011
                    y: 21.3256
                }
                PathLine {
                    x: 106.997
                    y: 22.4713
                }
                PathLine {
                    x: 107.954
                    y: 23.6418
                }
                PathLine {
                    x: 108.881
                    y: 24.8365
                }
                PathLine {
                    x: 109.779
                    y: 26.055
                }
                PathLine {
                    x: 110.647
                    y: 27.2966
                }
                PathLine {
                    x: 111.483
                    y: 28.5609
                }
                PathLine {
                    x: 112.289
                    y: 29.8473
                }
                PathLine {
                    x: 113.063
                    y: 31.1552
                }
                PathLine {
                    x: 113.804
                    y: 32.4841
                }
                PathLine {
                    x: 114.512
                    y: 33.8335
                }
                PathLine {
                    x: 115.187
                    y: 35.2028
                }
                PathLine {
                    x: 115.827
                    y: 36.5914
                }
                PathLine {
                    x: 116.433
                    y: 37.9989
                }
                PathLine {
                    x: 117.004
                    y: 39.4247
                }
                PathLine {
                    x: 117.539
                    y: 40.8682
                }
                PathLine {
                    x: 118.038
                    y: 42.3288
                }
                PathLine {
                    x: 118.5
                    y: 43.8062
                }
                PathLine {
                    x: 118.925
                    y: 45.2996
                }
                PathLine {
                    x: 119.312
                    y: 46.8086
                }
                PathLine {
                    x: 119.66
                    y: 48.3326
                }
                PathLine {
                    x: 119.97
                    y: 49.8711
                }
                PathLine {
                    x: 120.24
                    y: 51.4235
                }
                PathLine {
                    x: 120.47
                    y: 52.9893
                }
                PathLine {
                    x: 120.659
                    y: 54.568
                }
                PathLine {
                    x: 120.808
                    y: 56.1589
                }
                PathLine {
                    x: 120.914
                    y: 57.7616
                }
                PathLine {
                    x: 120.978
                    y: 59.3755
                }
                PathLine {
                    x: 121
                    y: 61
                }
                PathLine {
                    x: 120.978
                    y: 62.6245
                }
                PathLine {
                    x: 120.914
                    y: 64.2384
                }
                PathLine {
                    x: 120.808
                    y: 65.8411
                }
                PathLine {
                    x: 120.659
                    y: 67.432
                }
                PathLine {
                    x: 120.47
                    y: 69.0107
                }
                PathLine {
                    x: 120.24
                    y: 70.5765
                }
                PathLine {
                    x: 119.97
                    y: 72.1289
                }
                PathLine {
                    x: 119.66
                    y: 73.6674
                }
                PathLine {
                    x: 119.312
                    y: 75.1914
                }
                PathLine {
                    x: 118.925
                    y: 76.7004
                }
                PathLine {
                    x: 118.5
                    y: 78.1938
                }
                PathLine {
                    x: 118.038
                    y: 79.6712
                }
                PathLine {
                    x: 117.539
                    y: 81.1318
                }
                PathLine {
                    x: 117.004
                    y: 82.5753
                }
                PathLine {
                    x: 116.433
                    y: 84.0011
                }
                PathLine {
                    x: 115.827
                    y: 85.4086
                }
                PathLine {
                    x: 115.187
                    y: 86.7972
                }
                PathLine {
                    x: 114.512
                    y: 88.1665
                }
                PathLine {
                    x: 113.804
                    y: 89.5159
                }
                PathLine {
                    x: 113.063
                    y: 90.8448
                }
                PathLine {
                    x: 112.289
                    y: 92.1527
                }
                PathLine {
                    x: 111.483
                    y: 93.4391
                }
                PathLine {
                    x: 110.647
                    y: 94.7034
                }
                PathLine {
                    x: 109.779
                    y: 95.945
                }
                PathLine {
                    x: 108.881
                    y: 97.1635
                }
                PathLine {
                    x: 107.954
                    y: 98.3582
                }
                PathLine {
                    x: 106.997
                    y: 99.5287
                }
                PathLine {
                    x: 106.011
                    y: 100.674
                }
                PathLine {
                    x: 104.998
                    y: 101.795
                }
                PathLine {
                    x: 103.957
                    y: 102.889
                }
                PathLine {
                    x: 102.889
                    y: 103.957
                }
                PathLine {
                    x: 101.795
                    y: 104.998
                }
                PathLine {
                    x: 100.674
                    y: 106.011
                }
                PathLine {
                    x: 99.5287
                    y: 106.997
                }
                PathLine {
                    x: 98.3582
                    y: 107.954
                }
                PathLine {
                    x: 97.1635
                    y: 108.881
                }
                PathLine {
                    x: 95.945
                    y: 109.779
                }
                PathLine {
                    x: 94.7034
                    y: 110.647
                }
                PathLine {
                    x: 93.4391
                    y: 111.483
                }
                PathLine {
                    x: 92.1527
                    y: 112.289
                }
                PathLine {
                    x: 90.8448
                    y: 113.063
                }
                PathLine {
                    x: 89.5159
                    y: 113.804
                }
                PathLine {
                    x: 88.1665
                    y: 114.512
                }
                PathLine {
                    x: 86.7972
                    y: 115.187
                }
                PathLine {
                    x: 85.4086
                    y: 115.827
                }
                PathLine {
                    x: 84.0011
                    y: 116.433
                }
                PathLine {
                    x: 82.5753
                    y: 117.004
                }
                PathLine {
                    x: 81.1318
                    y: 117.539
                }
                PathLine {
                    x: 79.6712
                    y: 118.038
                }
                PathLine {
                    x: 78.1938
                    y: 118.5
                }
                PathLine {
                    x: 76.7004
                    y: 118.925
                }
                PathLine {
                    x: 75.1914
                    y: 119.312
                }
                PathLine {
                    x: 73.6674
                    y: 119.66
                }
                PathLine {
                    x: 72.1289
                    y: 119.97
                }
                PathLine {
                    x: 70.5765
                    y: 120.24
                }
                PathLine {
                    x: 69.0107
                    y: 120.47
                }
                PathLine {
                    x: 67.432
                    y: 120.659
                }
                PathLine {
                    x: 65.8411
                    y: 120.808
                }
                PathLine {
                    x: 64.2384
                    y: 120.914
                }
                PathLine {
                    x: 62.6245
                    y: 120.978
                }
                PathLine {
                    x: 61
                    y: 121
                }
                PathLine {
                    x: 59.3755
                    y: 120.978
                }
                PathLine {
                    x: 57.7616
                    y: 120.914
                }
                PathLine {
                    x: 56.1589
                    y: 120.808
                }
                PathLine {
                    x: 54.568
                    y: 120.659
                }
                PathLine {
                    x: 52.9893
                    y: 120.47
                }
                PathLine {
                    x: 51.4235
                    y: 120.24
                }
                PathLine {
                    x: 49.8711
                    y: 119.97
                }
                PathLine {
                    x: 48.3326
                    y: 119.66
                }
                PathLine {
                    x: 46.8086
                    y: 119.312
                }
                PathLine {
                    x: 45.2996
                    y: 118.925
                }
                PathLine {
                    x: 43.8062
                    y: 118.5
                }
                PathLine {
                    x: 42.3288
                    y: 118.038
                }
                PathLine {
                    x: 40.8682
                    y: 117.539
                }
                PathLine {
                    x: 39.4247
                    y: 117.004
                }
                PathLine {
                    x: 37.9989
                    y: 116.433
                }
                PathLine {
                    x: 36.5914
                    y: 115.827
                }
                PathLine {
                    x: 35.2028
                    y: 115.187
                }
                PathLine {
                    x: 33.8335
                    y: 114.512
                }
                PathLine {
                    x: 32.4841
                    y: 113.804
                }
                PathLine {
                    x: 31.1552
                    y: 113.063
                }
                PathLine {
                    x: 29.8473
                    y: 112.289
                }
                PathLine {
                    x: 28.5609
                    y: 111.483
                }
                PathLine {
                    x: 27.2966
                    y: 110.647
                }
                PathLine {
                    x: 26.055
                    y: 109.779
                }
                PathLine {
                    x: 24.8365
                    y: 108.881
                }
                PathLine {
                    x: 23.6418
                    y: 107.954
                }
                PathLine {
                    x: 22.4713
                    y: 106.997
                }
                PathLine {
                    x: 21.3256
                    y: 106.011
                }
                PathLine {
                    x: 20.2053
                    y: 104.998
                }
                PathLine {
                    x: 19.1109
                    y: 103.957
                }
                PathLine {
                    x: 18.0429
                    y: 102.889
                }
                PathLine {
                    x: 17.002
                    y: 101.795
                }
                PathLine {
                    x: 15.9885
                    y: 100.674
                }
                PathLine {
                    x: 15.0032
                    y: 99.5287
                }
                PathLine {
                    x: 14.0464
                    y: 98.3582
                }
                PathLine {
                    x: 13.1188
                    y: 97.1635
                }
                PathLine {
                    x: 12.221
                    y: 95.945
                }
                PathLine {
                    x: 11.3534
                    y: 94.7034
                }
                PathLine {
                    x: 10.5165
                    y: 93.4391
                }
                PathLine {
                    x: 9.71106
                    y: 92.1527
                }
                PathLine {
                    x: 8.93747
                    y: 90.8448
                }
                PathLine {
                    x: 8.19631
                    y: 89.5159
                }
                PathLine {
                    x: 7.48813
                    y: 88.1665
                }
                PathLine {
                    x: 6.81346
                    y: 86.7972
                }
                PathLine {
                    x: 6.17286
                    y: 85.4086
                }
                PathLine {
                    x: 5.56687
                    y: 84.0011
                }
                PathLine {
                    x: 4.99603
                    y: 82.5753
                }
                PathLine {
                    x: 4.46089
                    y: 81.1318
                }
                PathLine {
                    x: 3.96198
                    y: 79.6712
                }
                PathLine {
                    x: 3.49986
                    y: 78.1938
                }
                PathLine {
                    x: 3.07507
                    y: 76.7004
                }
                PathLine {
                    x: 2.68816
                    y: 75.1914
                }
                PathLine {
                    x: 2.33966
                    y: 73.6674
                }
                PathLine {
                    x: 2.03012
                    y: 72.1289
                }
                PathLine {
                    x: 1.76009
                    y: 70.5765
                }
                PathLine {
                    x: 1.5301
                    y: 69.0107
                }
                PathLine {
                    x: 1.34072
                    y: 67.432
                }
                PathLine {
                    x: 1.19247
                    y: 65.8411
                }
                PathLine {
                    x: 1.0859
                    y: 64.2384
                }
                PathLine {
                    x: 1.02156
                    y: 62.6245
                }
                PathLine {
                    x: 0.999998
                    y: 61
                }
            }
        }
    }
}
