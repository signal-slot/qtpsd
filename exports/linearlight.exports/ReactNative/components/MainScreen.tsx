import React from 'react';
import { View, StyleSheet, Image } from 'react-native';

const MainScreen: React.FC = () => {
  return (
    <View style={styles.root}>
      <Image
        source={require('../assets/images/background.png')}
        style={styles.style0}
        resizeMode='contain'
      />
      <Image
        source={require('../assets/images/linear_light_layer.png')}
        style={styles.style1}
        resizeMode='contain'
      />
    </View>
  );
};

const styles = StyleSheet.create({
  root: {
    flex: 1,
    width: 200,
    height: 200,
    backgroundColor: '#FFFFFF',
  },
  style0: {
    position: 'absolute',
    left: 0,
    top: 0,
    width: 200,
    height: 200,
  },
  style1: {
    position: 'absolute',
    left: 0,
    top: 0,
    width: 200,
    height: 200,
  },
});

export default MainScreen;
