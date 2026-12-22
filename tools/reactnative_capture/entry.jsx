// Bundle entry of the React Native capture. "@qtpsd/screen" is resolved by
// capture.mjs to the export's components/MainScreen.tsx; "react-native" is
// aliased to react-native-web.
import React from 'react';
import { createRoot } from 'react-dom/client';
import MainScreen from '@qtpsd/screen';

class Boundary extends React.Component {
  constructor(props) {
    super(props);
    this.state = { error: null };
  }
  static getDerivedStateFromError(error) {
    return { error };
  }
  componentDidCatch(error) {
    window.__qtpsdError = String((error && error.stack) || error);
  }
  render() {
    return this.state.error ? null : this.props.children;
  }
}

createRoot(document.getElementById('root')).render(
  <Boundary>
    <MainScreen />
  </Boundary>
);
window.__qtpsdRendered = true;
