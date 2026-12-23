import React from 'react';
import { View, StyleSheet, Text } from 'react-native';

const MainScreen: React.FC = () => {
  return (
    <View style={styles.root}>
      <View style={styles.style0}>
        <Text style={styles.style1}>{'文字列中に\n改行'}</Text>
        <Text style={styles.style2}>
          <Text style={styles.style3}>{'文字列'}</Text>
          <Text style={styles.style4}>{'中'}</Text>
          <Text style={styles.style5}>{'に\n別'}</Text>
          <Text style={styles.style6}>{'フォント'}</Text>
        </Text>
        <Text style={styles.style7}>{'Shift\n+改行'}</Text>
        <Text style={styles.style8}>{'段落テキストは折り返される'}</Text>
      </View>
    </View>
  );
};

const styles = StyleSheet.create({
  root: {
    flex: 1,
    width: 320,
    height: 240,
    backgroundColor: '#FFFFFF',
    overflow: 'hidden',
    isolation: 'isolate',
  },
  style0: {
    position: 'absolute',
    left: 0,
    top: 0,
    width: 320,
    height: 240,
    backgroundColor: '#012401',
    overflow: 'hidden',
  },
  style1: {
    position: 'absolute',
    left: -48,
    top: 0,
    width: 260,
    fontFamily: 'Source Han Sans',
    fontSize: 30,
    color: '#EAC3C3',
    fontWeight: '500',
    letterSpacing: 3,
    lineHeight: 52.5,
    textAlign: 'center',
    includeFontPadding: false,
  },
  style2: {
    position: 'absolute',
    left: 121,
    top: 0,
    width: 240,
    fontFamily: 'Koz Go Pr6N',
    fontSize: 30,
    lineHeight: 52.5,
    textAlign: 'center',
    includeFontPadding: false,
  },
  style3: {
    fontFamily: 'Koz Go Pr6N',
    fontSize: 30,
    color: '#EAC3C3',
    letterSpacing: 3,
  },
  style4: {
    fontFamily: 'Koz Go Pr6N',
    fontSize: 16,
    color: '#EAC3C3',
    letterSpacing: 1.6,
  },
  style5: {
    fontFamily: 'Koz Go Pr6N',
    fontSize: 30,
    color: '#EAC3C3',
    letterSpacing: 3,
  },
  style6: {
    fontFamily: 'Source Han Sans',
    fontSize: 18,
    color: '#EAC3C3',
    fontWeight: '500',
    letterSpacing: 1.8,
  },
  style7: {
    position: 'absolute',
    left: -16,
    top: 100,
    width: 167,
    fontFamily: 'Koz Go Pr6N',
    fontSize: 30,
    color: '#EAC3C3',
    letterSpacing: 3,
    lineHeight: 52.5,
    textAlign: 'center',
    includeFontPadding: false,
  },
  style8: {
    position: 'absolute',
    left: 160,
    top: 101,
    width: 158,
    fontFamily: 'Koz Go Pr6N',
    fontSize: 24,
    color: '#EAC3C3',
    letterSpacing: 2.4,
    lineHeight: 42,
    textAlign: 'center',
    includeFontPadding: false,
  },
});

export default MainScreen;
