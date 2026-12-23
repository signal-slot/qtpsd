import React from 'react';
import { View, StyleSheet, Text } from 'react-native';

const MainScreen: React.FC = () => {
  return (
    <View style={styles.root}>
      <View style={styles.style0}>
        <View style={styles.style1} />
        <View style={styles.style2} />
        <Text style={styles.style3}>{'shooting'}</Text>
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
    backgroundColor: '#1B868A',
    overflow: 'hidden',
  },
  style1: {
    position: 'absolute',
    left: 29,
    top: 19,
    width: 242,
    height: 100,
    backgroundColor: '#A8F6ED',
  },
  style2: {
    position: 'absolute',
    left: 29,
    top: 19,
    width: 242,
    height: 52,
    backgroundColor: '#7F64F6',
  },
  style3: {
    position: 'absolute',
    left: -50,
    top: 41,
    width: 400,
    fontFamily: 'Source Han Sans',
    fontSize: 50,
    color: '#000000',
    fontWeight: '500',
    letterSpacing: 5,
    lineHeight: 12,
    textAlign: 'center',
    includeFontPadding: false,
  },
});

export default MainScreen;
