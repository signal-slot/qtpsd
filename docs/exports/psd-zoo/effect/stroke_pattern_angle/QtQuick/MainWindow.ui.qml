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
            Image {
                id: _pattern_border0_2_tile
                source: "images/pattern_34503e35_e962_764c_9030_58be03b4b278.png"
                visible: false
            }
            ShaderEffectSource {
                id: _pattern_border0_2
                height: 16
                sourceItem: _pattern_border0_2_tile
                visible: false
                width: 16
                wrapMode: ShaderEffectSource.Repeat
            }
            ShapePath {
                fillColor: _pattern_border0_2.GraphicsInfo.api === GraphicsInfo.Software ? "transparent" : "#c194c1"
                fillItem: _pattern_border0_2
                fillRule: ShapePath.OddEvenFill
                fillTransform: PlanarTransform.fromTranslate(-39, -39).times(PlanarTransform.fromRotate(-45))
                strokeColor: "transparent"
                strokeWidth: 0
                PathMove {
                    x: -15
                    y: 61
                }
                PathLine {
                    x: -14.9917
                    y: 59.9652
                }
                PathLine {
                    x: -14.9669
                    y: 58.9237
                }
                PathLine {
                    x: -14.9258
                    y: 57.8763
                }
                PathLine {
                    x: -14.8688
                    y: 56.8239
                }
                PathLine {
                    x: -14.7961
                    y: 55.7674
                }
                PathLine {
                    x: -14.708
                    y: 54.7076
                }
                PathLine {
                    x: -14.6047
                    y: 53.6453
                }
                PathLine {
                    x: -14.4864
                    y: 52.5815
                }
                PathLine {
                    x: -14.3535
                    y: 51.517
                }
                PathLine {
                    x: -14.2063
                    y: 50.4526
                }
                PathLine {
                    x: -14.0449
                    y: 49.3893
                }
                PathLine {
                    x: -13.8696
                    y: 48.3279
                }
                PathLine {
                    x: -13.6807
                    y: 47.2693
                }
                PathLine {
                    x: -13.4784
                    y: 46.2143
                }
                PathLine {
                    x: -13.2631
                    y: 45.1638
                }
                PathLine {
                    x: -13.035
                    y: 44.1186
                }
                PathLine {
                    x: -12.7943
                    y: 43.0797
                }
                PathLine {
                    x: -12.5412
                    y: 42.0478
                }
                PathLine {
                    x: -12.2762
                    y: 41.0239
                }
                PathLine {
                    x: -11.9994
                    y: 40.0088
                }
                PathLine {
                    x: -11.711
                    y: 39.0034
                }
                PathLine {
                    x: -11.4114
                    y: 38.0086
                }
                PathLine {
                    x: -11.1008
                    y: 37.0251
                }
                PathLine {
                    x: -10.7795
                    y: 36.054
                }
                PathLine {
                    x: -10.4477
                    y: 35.0959
                }
                PathLine {
                    x: -10.1057
                    y: 34.1519
                }
                PathLine {
                    x: -9.7537
                    y: 33.2227
                }
                PathLine {
                    x: -9.39205
                    y: 32.3093
                }
                PathLine {
                    x: -9.02098
                    y: 31.4125
                }
                PathLine {
                    x: -8.55179
                    y: 30.3315
                }
                PathLine {
                    x: -8.05769
                    y: 29.2478
                }
                PathLine {
                    x: -7.53959
                    y: 28.1626
                }
                PathLine {
                    x: -6.99842
                    y: 27.0771
                }
                PathLine {
                    x: -6.43508
                    y: 25.9927
                }
                PathLine {
                    x: -5.85049
                    y: 24.9105
                }
                PathLine {
                    x: -5.24557
                    y: 23.8318
                }
                PathLine {
                    x: -4.62124
                    y: 22.7579
                }
                PathLine {
                    x: -3.97842
                    y: 21.6901
                }
                PathLine {
                    x: -3.31802
                    y: 20.6296
                }
                PathLine {
                    x: -2.64095
                    y: 19.5778
                }
                PathLine {
                    x: -1.94814
                    y: 18.5357
                }
                PathLine {
                    x: -1.2405
                    y: 17.5048
                }
                PathLine {
                    x: -0.518957
                    y: 16.4863
                }
                PathLine {
                    x: 0.215585
                    y: 15.4814
                }
                PathLine {
                    x: 0.962203
                    y: 14.4914
                }
                PathLine {
                    x: 1.71998
                    y: 13.5176
                }
                PathLine {
                    x: 2.488
                    y: 12.5612
                }
                PathLine {
                    x: 3.26535
                    y: 11.6235
                }
                PathLine {
                    x: 4.05111
                    y: 10.7058
                }
                PathLine {
                    x: 4.84436
                    y: 9.80933
                }
                PathLine {
                    x: 5.64418
                    y: 8.93534
                }
                PathLine {
                    x: 6.44966
                    y: 8.0851
                }
                PathLine {
                    x: 7.25988
                    y: 7.25988
                }
                PathLine {
                    x: 8.0851
                    y: 6.44966
                }
                PathLine {
                    x: 8.93534
                    y: 5.64418
                }
                PathLine {
                    x: 9.80933
                    y: 4.84436
                }
                PathLine {
                    x: 10.7058
                    y: 4.05111
                }
                PathLine {
                    x: 11.6235
                    y: 3.26535
                }
                PathLine {
                    x: 12.5612
                    y: 2.488
                }
                PathLine {
                    x: 13.5176
                    y: 1.71998
                }
                PathLine {
                    x: 14.4914
                    y: 0.962203
                }
                PathLine {
                    x: 15.4814
                    y: 0.215585
                }
                PathLine {
                    x: 16.4863
                    y: -0.518957
                }
                PathLine {
                    x: 17.5048
                    y: -1.2405
                }
                PathLine {
                    x: 18.5357
                    y: -1.94814
                }
                PathLine {
                    x: 19.5778
                    y: -2.64095
                }
                PathLine {
                    x: 20.6296
                    y: -3.31802
                }
                PathLine {
                    x: 21.6901
                    y: -3.97842
                }
                PathLine {
                    x: 22.7579
                    y: -4.62124
                }
                PathLine {
                    x: 23.8318
                    y: -5.24557
                }
                PathLine {
                    x: 24.9105
                    y: -5.85049
                }
                PathLine {
                    x: 25.9927
                    y: -6.43508
                }
                PathLine {
                    x: 27.0771
                    y: -6.99842
                }
                PathLine {
                    x: 28.1626
                    y: -7.53959
                }
                PathLine {
                    x: 29.2478
                    y: -8.05769
                }
                PathLine {
                    x: 30.3315
                    y: -8.55179
                }
                PathLine {
                    x: 31.4125
                    y: -9.02098
                }
                PathLine {
                    x: 32.3093
                    y: -9.39205
                }
                PathLine {
                    x: 33.2227
                    y: -9.7537
                }
                PathLine {
                    x: 34.1519
                    y: -10.1057
                }
                PathLine {
                    x: 35.0959
                    y: -10.4477
                }
                PathLine {
                    x: 36.054
                    y: -10.7795
                }
                PathLine {
                    x: 37.0251
                    y: -11.1008
                }
                PathLine {
                    x: 38.0086
                    y: -11.4114
                }
                PathLine {
                    x: 39.0034
                    y: -11.711
                }
                PathLine {
                    x: 40.0088
                    y: -11.9994
                }
                PathLine {
                    x: 41.0239
                    y: -12.2762
                }
                PathLine {
                    x: 42.0478
                    y: -12.5412
                }
                PathLine {
                    x: 43.0797
                    y: -12.7943
                }
                PathLine {
                    x: 44.1186
                    y: -13.035
                }
                PathLine {
                    x: 45.1638
                    y: -13.2631
                }
                PathLine {
                    x: 46.2143
                    y: -13.4784
                }
                PathLine {
                    x: 47.2693
                    y: -13.6807
                }
                PathLine {
                    x: 48.3279
                    y: -13.8696
                }
                PathLine {
                    x: 49.3893
                    y: -14.0449
                }
                PathLine {
                    x: 50.4526
                    y: -14.2063
                }
                PathLine {
                    x: 51.517
                    y: -14.3535
                }
                PathLine {
                    x: 52.5815
                    y: -14.4864
                }
                PathLine {
                    x: 53.6453
                    y: -14.6047
                }
                PathLine {
                    x: 54.7076
                    y: -14.708
                }
                PathLine {
                    x: 55.7674
                    y: -14.7961
                }
                PathLine {
                    x: 56.8239
                    y: -14.8688
                }
                PathLine {
                    x: 57.8763
                    y: -14.9258
                }
                PathLine {
                    x: 58.9237
                    y: -14.9669
                }
                PathLine {
                    x: 59.9652
                    y: -14.9917
                }
                PathLine {
                    x: 61
                    y: -15
                }
                PathLine {
                    x: 62.0348
                    y: -14.9917
                }
                PathLine {
                    x: 63.0763
                    y: -14.9669
                }
                PathLine {
                    x: 64.1237
                    y: -14.9258
                }
                PathLine {
                    x: 65.1761
                    y: -14.8688
                }
                PathLine {
                    x: 66.2326
                    y: -14.7961
                }
                PathLine {
                    x: 67.2924
                    y: -14.708
                }
                PathLine {
                    x: 68.3547
                    y: -14.6047
                }
                PathLine {
                    x: 69.4185
                    y: -14.4864
                }
                PathLine {
                    x: 70.483
                    y: -14.3535
                }
                PathLine {
                    x: 71.5474
                    y: -14.2063
                }
                PathLine {
                    x: 72.6107
                    y: -14.0449
                }
                PathLine {
                    x: 73.6721
                    y: -13.8696
                }
                PathLine {
                    x: 74.7307
                    y: -13.6807
                }
                PathLine {
                    x: 75.7857
                    y: -13.4784
                }
                PathLine {
                    x: 76.8362
                    y: -13.2631
                }
                PathLine {
                    x: 77.8814
                    y: -13.035
                }
                PathLine {
                    x: 78.9203
                    y: -12.7943
                }
                PathLine {
                    x: 79.9522
                    y: -12.5412
                }
                PathLine {
                    x: 80.9761
                    y: -12.2762
                }
                PathLine {
                    x: 81.9912
                    y: -11.9994
                }
                PathLine {
                    x: 82.9966
                    y: -11.711
                }
                PathLine {
                    x: 83.9914
                    y: -11.4114
                }
                PathLine {
                    x: 84.9749
                    y: -11.1008
                }
                PathLine {
                    x: 85.946
                    y: -10.7795
                }
                PathLine {
                    x: 86.9041
                    y: -10.4477
                }
                PathLine {
                    x: 87.8481
                    y: -10.1057
                }
                PathLine {
                    x: 88.7773
                    y: -9.7537
                }
                PathLine {
                    x: 89.6907
                    y: -9.39205
                }
                PathLine {
                    x: 90.5875
                    y: -9.02098
                }
                PathLine {
                    x: 91.6685
                    y: -8.55179
                }
                PathLine {
                    x: 92.7522
                    y: -8.05769
                }
                PathLine {
                    x: 93.8374
                    y: -7.53959
                }
                PathLine {
                    x: 94.9229
                    y: -6.99842
                }
                PathLine {
                    x: 96.0073
                    y: -6.43508
                }
                PathLine {
                    x: 97.0895
                    y: -5.85049
                }
                PathLine {
                    x: 98.1682
                    y: -5.24557
                }
                PathLine {
                    x: 99.2421
                    y: -4.62124
                }
                PathLine {
                    x: 100.31
                    y: -3.97842
                }
                PathLine {
                    x: 101.37
                    y: -3.31802
                }
                PathLine {
                    x: 102.422
                    y: -2.64095
                }
                PathLine {
                    x: 103.464
                    y: -1.94814
                }
                PathLine {
                    x: 104.495
                    y: -1.2405
                }
                PathLine {
                    x: 105.514
                    y: -0.518957
                }
                PathLine {
                    x: 106.519
                    y: 0.215585
                }
                PathLine {
                    x: 107.509
                    y: 0.962203
                }
                PathLine {
                    x: 108.482
                    y: 1.71998
                }
                PathLine {
                    x: 109.439
                    y: 2.488
                }
                PathLine {
                    x: 110.376
                    y: 3.26535
                }
                PathLine {
                    x: 111.294
                    y: 4.05111
                }
                PathLine {
                    x: 112.191
                    y: 4.84436
                }
                PathLine {
                    x: 113.065
                    y: 5.64418
                }
                PathLine {
                    x: 113.915
                    y: 6.44966
                }
                PathLine {
                    x: 114.74
                    y: 7.25988
                }
                PathLine {
                    x: 115.55
                    y: 8.0851
                }
                PathLine {
                    x: 116.356
                    y: 8.93534
                }
                PathLine {
                    x: 117.156
                    y: 9.80933
                }
                PathLine {
                    x: 117.949
                    y: 10.7058
                }
                PathLine {
                    x: 118.735
                    y: 11.6235
                }
                PathLine {
                    x: 119.512
                    y: 12.5612
                }
                PathLine {
                    x: 120.28
                    y: 13.5176
                }
                PathLine {
                    x: 121.038
                    y: 14.4914
                }
                PathLine {
                    x: 121.784
                    y: 15.4814
                }
                PathLine {
                    x: 122.519
                    y: 16.4863
                }
                PathLine {
                    x: 123.241
                    y: 17.5048
                }
                PathLine {
                    x: 123.948
                    y: 18.5357
                }
                PathLine {
                    x: 124.641
                    y: 19.5778
                }
                PathLine {
                    x: 125.318
                    y: 20.6296
                }
                PathLine {
                    x: 125.978
                    y: 21.6901
                }
                PathLine {
                    x: 126.621
                    y: 22.7579
                }
                PathLine {
                    x: 127.246
                    y: 23.8318
                }
                PathLine {
                    x: 127.85
                    y: 24.9105
                }
                PathLine {
                    x: 128.435
                    y: 25.9927
                }
                PathLine {
                    x: 128.998
                    y: 27.0771
                }
                PathLine {
                    x: 129.54
                    y: 28.1626
                }
                PathLine {
                    x: 130.058
                    y: 29.2478
                }
                PathLine {
                    x: 130.552
                    y: 30.3315
                }
                PathLine {
                    x: 131.021
                    y: 31.4125
                }
                PathLine {
                    x: 131.392
                    y: 32.3093
                }
                PathLine {
                    x: 131.754
                    y: 33.2227
                }
                PathLine {
                    x: 132.106
                    y: 34.1519
                }
                PathLine {
                    x: 132.448
                    y: 35.0959
                }
                PathLine {
                    x: 132.779
                    y: 36.054
                }
                PathLine {
                    x: 133.101
                    y: 37.0251
                }
                PathLine {
                    x: 133.411
                    y: 38.0086
                }
                PathLine {
                    x: 133.711
                    y: 39.0034
                }
                PathLine {
                    x: 133.999
                    y: 40.0088
                }
                PathLine {
                    x: 134.276
                    y: 41.0239
                }
                PathLine {
                    x: 134.541
                    y: 42.0478
                }
                PathLine {
                    x: 134.794
                    y: 43.0797
                }
                PathLine {
                    x: 135.035
                    y: 44.1186
                }
                PathLine {
                    x: 135.263
                    y: 45.1638
                }
                PathLine {
                    x: 135.478
                    y: 46.2143
                }
                PathLine {
                    x: 135.681
                    y: 47.2693
                }
                PathLine {
                    x: 135.87
                    y: 48.3279
                }
                PathLine {
                    x: 136.045
                    y: 49.3893
                }
                PathLine {
                    x: 136.206
                    y: 50.4526
                }
                PathLine {
                    x: 136.354
                    y: 51.517
                }
                PathLine {
                    x: 136.486
                    y: 52.5815
                }
                PathLine {
                    x: 136.605
                    y: 53.6453
                }
                PathLine {
                    x: 136.708
                    y: 54.7076
                }
                PathLine {
                    x: 136.796
                    y: 55.7674
                }
                PathLine {
                    x: 136.869
                    y: 56.8239
                }
                PathLine {
                    x: 136.926
                    y: 57.8763
                }
                PathLine {
                    x: 136.967
                    y: 58.9237
                }
                PathLine {
                    x: 136.992
                    y: 59.9652
                }
                PathLine {
                    x: 137
                    y: 61
                }
                PathLine {
                    x: 136.992
                    y: 62.0348
                }
                PathLine {
                    x: 136.967
                    y: 63.0763
                }
                PathLine {
                    x: 136.926
                    y: 64.1237
                }
                PathLine {
                    x: 136.869
                    y: 65.1761
                }
                PathLine {
                    x: 136.796
                    y: 66.2326
                }
                PathLine {
                    x: 136.708
                    y: 67.2924
                }
                PathLine {
                    x: 136.605
                    y: 68.3547
                }
                PathLine {
                    x: 136.486
                    y: 69.4185
                }
                PathLine {
                    x: 136.354
                    y: 70.483
                }
                PathLine {
                    x: 136.206
                    y: 71.5474
                }
                PathLine {
                    x: 136.045
                    y: 72.6107
                }
                PathLine {
                    x: 135.87
                    y: 73.6721
                }
                PathLine {
                    x: 135.681
                    y: 74.7307
                }
                PathLine {
                    x: 135.478
                    y: 75.7857
                }
                PathLine {
                    x: 135.263
                    y: 76.8362
                }
                PathLine {
                    x: 135.035
                    y: 77.8814
                }
                PathLine {
                    x: 134.794
                    y: 78.9203
                }
                PathLine {
                    x: 134.541
                    y: 79.9522
                }
                PathLine {
                    x: 134.276
                    y: 80.9761
                }
                PathLine {
                    x: 133.999
                    y: 81.9912
                }
                PathLine {
                    x: 133.711
                    y: 82.9966
                }
                PathLine {
                    x: 133.411
                    y: 83.9914
                }
                PathLine {
                    x: 133.101
                    y: 84.9749
                }
                PathLine {
                    x: 132.779
                    y: 85.946
                }
                PathLine {
                    x: 132.448
                    y: 86.9041
                }
                PathLine {
                    x: 132.106
                    y: 87.8481
                }
                PathLine {
                    x: 131.754
                    y: 88.7773
                }
                PathLine {
                    x: 131.392
                    y: 89.6907
                }
                PathLine {
                    x: 131.021
                    y: 90.5875
                }
                PathLine {
                    x: 130.552
                    y: 91.6685
                }
                PathLine {
                    x: 130.058
                    y: 92.7522
                }
                PathLine {
                    x: 129.54
                    y: 93.8374
                }
                PathLine {
                    x: 128.998
                    y: 94.9229
                }
                PathLine {
                    x: 128.435
                    y: 96.0073
                }
                PathLine {
                    x: 127.85
                    y: 97.0895
                }
                PathLine {
                    x: 127.246
                    y: 98.1682
                }
                PathLine {
                    x: 126.621
                    y: 99.2421
                }
                PathLine {
                    x: 125.978
                    y: 100.31
                }
                PathLine {
                    x: 125.318
                    y: 101.37
                }
                PathLine {
                    x: 124.641
                    y: 102.422
                }
                PathLine {
                    x: 123.948
                    y: 103.464
                }
                PathLine {
                    x: 123.241
                    y: 104.495
                }
                PathLine {
                    x: 122.519
                    y: 105.514
                }
                PathLine {
                    x: 121.784
                    y: 106.519
                }
                PathLine {
                    x: 121.038
                    y: 107.509
                }
                PathLine {
                    x: 120.28
                    y: 108.482
                }
                PathLine {
                    x: 119.512
                    y: 109.439
                }
                PathLine {
                    x: 118.735
                    y: 110.376
                }
                PathLine {
                    x: 117.949
                    y: 111.294
                }
                PathLine {
                    x: 117.156
                    y: 112.191
                }
                PathLine {
                    x: 116.356
                    y: 113.065
                }
                PathLine {
                    x: 115.55
                    y: 113.915
                }
                PathLine {
                    x: 114.74
                    y: 114.74
                }
                PathLine {
                    x: 113.915
                    y: 115.55
                }
                PathLine {
                    x: 113.065
                    y: 116.356
                }
                PathLine {
                    x: 112.191
                    y: 117.156
                }
                PathLine {
                    x: 111.294
                    y: 117.949
                }
                PathLine {
                    x: 110.376
                    y: 118.735
                }
                PathLine {
                    x: 109.439
                    y: 119.512
                }
                PathLine {
                    x: 108.482
                    y: 120.28
                }
                PathLine {
                    x: 107.509
                    y: 121.038
                }
                PathLine {
                    x: 106.519
                    y: 121.784
                }
                PathLine {
                    x: 105.514
                    y: 122.519
                }
                PathLine {
                    x: 104.495
                    y: 123.241
                }
                PathLine {
                    x: 103.464
                    y: 123.948
                }
                PathLine {
                    x: 102.422
                    y: 124.641
                }
                PathLine {
                    x: 101.37
                    y: 125.318
                }
                PathLine {
                    x: 100.31
                    y: 125.978
                }
                PathLine {
                    x: 99.2421
                    y: 126.621
                }
                PathLine {
                    x: 98.1682
                    y: 127.246
                }
                PathLine {
                    x: 97.0895
                    y: 127.85
                }
                PathLine {
                    x: 96.0073
                    y: 128.435
                }
                PathLine {
                    x: 94.9229
                    y: 128.998
                }
                PathLine {
                    x: 93.8374
                    y: 129.54
                }
                PathLine {
                    x: 92.7522
                    y: 130.058
                }
                PathLine {
                    x: 91.6685
                    y: 130.552
                }
                PathLine {
                    x: 90.5875
                    y: 131.021
                }
                PathLine {
                    x: 89.6907
                    y: 131.392
                }
                PathLine {
                    x: 88.7773
                    y: 131.754
                }
                PathLine {
                    x: 87.8481
                    y: 132.106
                }
                PathLine {
                    x: 86.9041
                    y: 132.448
                }
                PathLine {
                    x: 85.946
                    y: 132.779
                }
                PathLine {
                    x: 84.9749
                    y: 133.101
                }
                PathLine {
                    x: 83.9914
                    y: 133.411
                }
                PathLine {
                    x: 82.9966
                    y: 133.711
                }
                PathLine {
                    x: 81.9912
                    y: 133.999
                }
                PathLine {
                    x: 80.9761
                    y: 134.276
                }
                PathLine {
                    x: 79.9522
                    y: 134.541
                }
                PathLine {
                    x: 78.9203
                    y: 134.794
                }
                PathLine {
                    x: 77.8814
                    y: 135.035
                }
                PathLine {
                    x: 76.8362
                    y: 135.263
                }
                PathLine {
                    x: 75.7857
                    y: 135.478
                }
                PathLine {
                    x: 74.7307
                    y: 135.681
                }
                PathLine {
                    x: 73.6721
                    y: 135.87
                }
                PathLine {
                    x: 72.6107
                    y: 136.045
                }
                PathLine {
                    x: 71.5474
                    y: 136.206
                }
                PathLine {
                    x: 70.483
                    y: 136.354
                }
                PathLine {
                    x: 69.4185
                    y: 136.486
                }
                PathLine {
                    x: 68.3547
                    y: 136.605
                }
                PathLine {
                    x: 67.2924
                    y: 136.708
                }
                PathLine {
                    x: 66.2326
                    y: 136.796
                }
                PathLine {
                    x: 65.1761
                    y: 136.869
                }
                PathLine {
                    x: 64.1237
                    y: 136.926
                }
                PathLine {
                    x: 63.0763
                    y: 136.967
                }
                PathLine {
                    x: 62.0348
                    y: 136.992
                }
                PathLine {
                    x: 61
                    y: 137
                }
                PathLine {
                    x: 59.9652
                    y: 136.992
                }
                PathLine {
                    x: 58.9237
                    y: 136.967
                }
                PathLine {
                    x: 57.8763
                    y: 136.926
                }
                PathLine {
                    x: 56.8239
                    y: 136.869
                }
                PathLine {
                    x: 55.7674
                    y: 136.796
                }
                PathLine {
                    x: 54.7076
                    y: 136.708
                }
                PathLine {
                    x: 53.6453
                    y: 136.605
                }
                PathLine {
                    x: 52.5815
                    y: 136.486
                }
                PathLine {
                    x: 51.517
                    y: 136.354
                }
                PathLine {
                    x: 50.4526
                    y: 136.206
                }
                PathLine {
                    x: 49.3893
                    y: 136.045
                }
                PathLine {
                    x: 48.3279
                    y: 135.87
                }
                PathLine {
                    x: 47.2693
                    y: 135.681
                }
                PathLine {
                    x: 46.2143
                    y: 135.478
                }
                PathLine {
                    x: 45.1638
                    y: 135.263
                }
                PathLine {
                    x: 44.1186
                    y: 135.035
                }
                PathLine {
                    x: 43.0797
                    y: 134.794
                }
                PathLine {
                    x: 42.0478
                    y: 134.541
                }
                PathLine {
                    x: 41.0239
                    y: 134.276
                }
                PathLine {
                    x: 40.0088
                    y: 133.999
                }
                PathLine {
                    x: 39.0034
                    y: 133.711
                }
                PathLine {
                    x: 38.0086
                    y: 133.411
                }
                PathLine {
                    x: 37.0251
                    y: 133.101
                }
                PathLine {
                    x: 36.054
                    y: 132.779
                }
                PathLine {
                    x: 35.0959
                    y: 132.448
                }
                PathLine {
                    x: 34.1519
                    y: 132.106
                }
                PathLine {
                    x: 33.2227
                    y: 131.754
                }
                PathLine {
                    x: 32.3093
                    y: 131.392
                }
                PathLine {
                    x: 31.4125
                    y: 131.021
                }
                PathLine {
                    x: 30.3315
                    y: 130.552
                }
                PathLine {
                    x: 29.2478
                    y: 130.058
                }
                PathLine {
                    x: 28.1626
                    y: 129.54
                }
                PathLine {
                    x: 27.0771
                    y: 128.998
                }
                PathLine {
                    x: 25.9927
                    y: 128.435
                }
                PathLine {
                    x: 24.9105
                    y: 127.85
                }
                PathLine {
                    x: 23.8318
                    y: 127.246
                }
                PathLine {
                    x: 22.7579
                    y: 126.621
                }
                PathLine {
                    x: 21.6901
                    y: 125.978
                }
                PathLine {
                    x: 20.6296
                    y: 125.318
                }
                PathLine {
                    x: 19.5778
                    y: 124.641
                }
                PathLine {
                    x: 18.5357
                    y: 123.948
                }
                PathLine {
                    x: 17.5048
                    y: 123.241
                }
                PathLine {
                    x: 16.4863
                    y: 122.519
                }
                PathLine {
                    x: 15.4814
                    y: 121.784
                }
                PathLine {
                    x: 14.4914
                    y: 121.038
                }
                PathLine {
                    x: 13.5176
                    y: 120.28
                }
                PathLine {
                    x: 12.5612
                    y: 119.512
                }
                PathLine {
                    x: 11.6235
                    y: 118.735
                }
                PathLine {
                    x: 10.7058
                    y: 117.949
                }
                PathLine {
                    x: 9.80933
                    y: 117.156
                }
                PathLine {
                    x: 8.93534
                    y: 116.356
                }
                PathLine {
                    x: 8.0851
                    y: 115.55
                }
                PathLine {
                    x: 7.25988
                    y: 114.74
                }
                PathLine {
                    x: 6.44966
                    y: 113.915
                }
                PathLine {
                    x: 5.64418
                    y: 113.065
                }
                PathLine {
                    x: 4.84436
                    y: 112.191
                }
                PathLine {
                    x: 4.05111
                    y: 111.294
                }
                PathLine {
                    x: 3.26535
                    y: 110.376
                }
                PathLine {
                    x: 2.488
                    y: 109.439
                }
                PathLine {
                    x: 1.71998
                    y: 108.482
                }
                PathLine {
                    x: 0.962203
                    y: 107.509
                }
                PathLine {
                    x: 0.215585
                    y: 106.519
                }
                PathLine {
                    x: -0.518957
                    y: 105.514
                }
                PathLine {
                    x: -1.2405
                    y: 104.495
                }
                PathLine {
                    x: -1.94814
                    y: 103.464
                }
                PathLine {
                    x: -2.64095
                    y: 102.422
                }
                PathLine {
                    x: -3.31802
                    y: 101.37
                }
                PathLine {
                    x: -3.97842
                    y: 100.31
                }
                PathLine {
                    x: -4.62124
                    y: 99.2421
                }
                PathLine {
                    x: -5.24557
                    y: 98.1682
                }
                PathLine {
                    x: -5.85049
                    y: 97.0895
                }
                PathLine {
                    x: -6.43508
                    y: 96.0073
                }
                PathLine {
                    x: -6.99842
                    y: 94.9229
                }
                PathLine {
                    x: -7.53959
                    y: 93.8374
                }
                PathLine {
                    x: -8.05769
                    y: 92.7522
                }
                PathLine {
                    x: -8.55179
                    y: 91.6685
                }
                PathLine {
                    x: -9.02098
                    y: 90.5875
                }
                PathLine {
                    x: -9.39205
                    y: 89.6907
                }
                PathLine {
                    x: -9.7537
                    y: 88.7773
                }
                PathLine {
                    x: -10.1057
                    y: 87.8481
                }
                PathLine {
                    x: -10.4477
                    y: 86.9041
                }
                PathLine {
                    x: -10.7795
                    y: 85.946
                }
                PathLine {
                    x: -11.1008
                    y: 84.9749
                }
                PathLine {
                    x: -11.4114
                    y: 83.9914
                }
                PathLine {
                    x: -11.711
                    y: 82.9966
                }
                PathLine {
                    x: -11.9994
                    y: 81.9912
                }
                PathLine {
                    x: -12.2762
                    y: 80.9761
                }
                PathLine {
                    x: -12.5412
                    y: 79.9522
                }
                PathLine {
                    x: -12.7943
                    y: 78.9203
                }
                PathLine {
                    x: -13.035
                    y: 77.8814
                }
                PathLine {
                    x: -13.2631
                    y: 76.8362
                }
                PathLine {
                    x: -13.4784
                    y: 75.7857
                }
                PathLine {
                    x: -13.6807
                    y: 74.7307
                }
                PathLine {
                    x: -13.8696
                    y: 73.6721
                }
                PathLine {
                    x: -14.0449
                    y: 72.6107
                }
                PathLine {
                    x: -14.2063
                    y: 71.5474
                }
                PathLine {
                    x: -14.3535
                    y: 70.483
                }
                PathLine {
                    x: -14.4864
                    y: 69.4185
                }
                PathLine {
                    x: -14.6047
                    y: 68.3547
                }
                PathLine {
                    x: -14.708
                    y: 67.2924
                }
                PathLine {
                    x: -14.7961
                    y: 66.2326
                }
                PathLine {
                    x: -14.8688
                    y: 65.1761
                }
                PathLine {
                    x: -14.9258
                    y: 64.1237
                }
                PathLine {
                    x: -14.9669
                    y: 63.0763
                }
                PathLine {
                    x: -14.9917
                    y: 62.0348
                }
                PathLine {
                    x: -15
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
