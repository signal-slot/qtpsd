import React from 'react';
import { View, StyleSheet, Text } from 'react-native';

const MainScreen: React.FC = () => {
  return (
    <View style={styles.root}>
      <View style={styles.style0}>
        <View style={styles.style1}>
          <View style={styles.style2} />
          <View style={styles.style3} />
          <Text style={styles.style4}>{'Example1'}</Text>
        </View>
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
    backgroundColor: '#5D5206',
    overflow: 'hidden',
  },
  style1: {
    position: 'absolute',
    left: 0,
    top: 0,
  },
  style2: {
    position: 'absolute',
    left: 50,
    top: 80,
    width: 160,
    height: 60,
    backgroundColor: '#F5F5ED',
  },
  style3: {
    position: 'absolute',
    left: 53,
    top: 81,
    width: 155,
    height: 32,
    backgroundColor: '#F7E790',
  },
  style4: {
    position: 'absolute',
    left: 0,
    top: 70,
    width: 260,
    fontFamily: 'Source Han Sans',
    fontSize: 30,
    color: '#000000',
    fontWeight: '500',
    letterSpacing: 3,
    lineHeight: 52.5,
    textAlign: 'center',
    includeFontPadding: false,
  },
});

export default MainScreen;
