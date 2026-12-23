import React from 'react';
import { View, StyleSheet, Text } from 'react-native';

const MainScreen: React.FC = () => {
  return (
    <View style={styles.root}>
      <View style={styles.style0}>
        <Text style={styles.style1}>{'12pt'}</Text>
        <Text style={styles.style2}>{'150px'}</Text>
      </View>
    </View>
  );
};

const styles = StyleSheet.create({
  root: {
    flex: 1,
    width: 640,
    height: 240,
    backgroundColor: '#FFFFFF',
    overflow: 'hidden',
    isolation: 'isolate',
  },
  style0: {
    position: 'absolute',
    left: 0,
    top: 0,
    width: 640,
    height: 240,
    backgroundColor: '#012401',
    overflow: 'hidden',
  },
  style1: {
    position: 'absolute',
    left: -35,
    top: 13,
    width: 251,
    fontFamily: 'Source Han Sans',
    fontSize: 50,
    color: '#FFFFFF',
    fontWeight: '500',
    letterSpacing: 5,
    lineHeight: 87.5,
    textAlign: 'center',
    includeFontPadding: false,
  },
  style2: {
    position: 'absolute',
    left: -60,
    top: 9,
    width: 898,
    fontFamily: 'Source Han Sans',
    fontSize: 150,
    color: '#FFFFFF',
    fontWeight: '500',
    letterSpacing: 15,
    lineHeight: 262.5,
    textAlign: 'center',
    includeFontPadding: false,
  },
});

export default MainScreen;
