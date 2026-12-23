import React from 'react';
import { View, StyleSheet, Text } from 'react-native';

const MainScreen: React.FC = () => {
  return (
    <View style={styles.root}>
      <View style={styles.style0}>
        <Text style={styles.style1}>{'Example1'}</Text>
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
    backgroundColor: '#F7E790',
    overflow: 'hidden',
  },
  style1: {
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
