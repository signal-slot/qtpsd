// Applies a Photoshop Camera Raw filter adjustment layer (Clarity and Dehaze)
// to everything painted below it, at run time. The child subtree is sampled
// into an image every time it repaints and run through a chain of passes of
// shaders/psd_camera_raw.frag; the last pass paints the result in place of
// the child. Nothing is pre-rendered.
//
// The passes follow QPsdView's model (QtPsdGui applyClarity / applyDehaze,
// fitted against the Photoshop composites) and the QtQuick exporter's
// cameraraw.frag chain. They run on the canvas grid (the logical size); the
// intermediate values are stored encoded (see psd_camera_raw.frag):
//   clarity > 0: down (luma box mean to <= 64 texels a side), blurh/blurv
//     (Gaussian with sigma = the larger canvas side); the midtone local
//     contrast step itself is recomputed by every later pass
//   dehaze != 0: dark (colour and dark channel), reduce (atmospheric light A:
//     the mean colour of the texels with the brightest dark channel, 8x8
//     blocks down to one texel)
//   dehaze > 0: rimh/rimv (Gaussian sigma 13.5 of luma for the darken-only
//     rim step), trans (raw transmission and guide), boxh/boxv + coef +
//     coefh/coefv (guided filter, radius 20, eps 0.0007)
//   final: the dehazed colour (or haze added for dehaze < 0) at device
//     resolution, mixed with the layers below by the layer opacity and the
//     weight mask.

import 'dart:math' as math;
import 'dart:ui' as ui;

import 'package:flutter/material.dart';
import 'package:flutter/rendering.dart';
import 'package:flutter/services.dart';

class PsdCameraRaw extends StatefulWidget {
  const PsdCameraRaw({
    super.key,
    this.clarity = 0.0,
    this.dehaze = 0.0,
    this.opacity = 1.0,
    this.weightAsset,
    required this.child,
  });

  /// Camera Raw Clarity amount (0..100; negative amounts are not applied)
  final double clarity;

  /// Camera Raw Dehaze amount (-100..100)
  final double dehaze;

  /// Layer opacity (0..1)
  final double opacity;

  /// Canvas-sized weight mask (raster mask and clipping base coverage)
  final String? weightAsset;
  final Widget child;

  @override
  State<PsdCameraRaw> createState() => _PsdCameraRawState();
}

// Pass numbers of psd_camera_raw.frag
const int _passDownLuma = 0;
const int _passBlur = 1;
const int _passDark = 2;
const int _passReduce = 3;
const int _passTrans = 4;
const int _passBox = 5;
const int _passCoef = 6;
const int _passFinal = 7;

class _PsdCameraRawState extends State<PsdCameraRaw> {
  static ui.FragmentProgram? _program;
  static final Map<String, ui.Image> _imageCache = {};
  static ui.Image? _blank;

  bool _loaded = false;
  ui.Image? _weight;

  // Float uniform order in shaders/psd_camera_raw.frag, after uSize
  static const List<String> _uniformNames = [
    'crPass', 'canvasW', 'canvasH', 'inW', 'inH', 'inComps', 'outW', 'dirX',
    'lumaIn', 'sigma', 'radius', 'cell', 'lowW', 'lowH', 'clarityStrength',
    'rimStrength', 'strength', 'expo', 'eps', 'finalMode', 'adjWeight',
    'useWeightMask',
  ];

  @override
  void initState() {
    super.initState();
    _load();
  }

  static ui.Image _blankImage() {
    if (_blank != null) {
      return _blank!;
    }
    final recorder = ui.PictureRecorder();
    Canvas(recorder).drawRect(
      const Rect.fromLTWH(0, 0, 1, 1),
      Paint()..color = const Color(0xFFFFFFFF),
    );
    _blank = recorder.endRecording().toImageSync(1, 1);
    return _blank!;
  }

  Future<ui.Image> _loadImage(String asset) async {
    final cached = _imageCache[asset];
    if (cached != null) {
      return cached;
    }
    final data = await rootBundle.load(asset);
    final codec = await ui.instantiateImageCodec(data.buffer.asUint8List());
    final frame = await codec.getNextFrame();
    _imageCache[asset] = frame.image;
    return frame.image;
  }

  Future<void> _load() async {
    final ui.Image? weight;
    try {
      _program ??=
          await ui.FragmentProgram.fromAsset('shaders/psd_camera_raw.frag');
      weight = widget.weightAsset != null
          ? await _loadImage(widget.weightAsset!)
          : null;
    } catch (e) {
      // Degrade gracefully: the child renders unadjusted
      debugPrint('PsdCameraRaw: failed to load shader: $e');
      return;
    }
    if (!mounted) {
      return;
    }
    setState(() {
      _loaded = true;
      _weight = weight;
    });
  }

  // Standard deviation of the three box passes QPsdView blurs with (box
  // radius round((sqrt(4 sigma^2 + 1) - 1) / 2))
  static double _threeBoxSigma(double sigma) {
    final r = math.max(
        1, ((math.sqrt(4.0 * sigma * sigma + 1.0) - 1.0) / 2.0).round());
    return math.sqrt(((2.0 * r + 1.0) * (2.0 * r + 1.0) - 1.0) / 4.0);
  }

  void _paint(ui.Image src, Size size, Canvas canvas) {
    final w = math.max(1, size.width.round());
    final h = math.max(1, size.height.round());
    final clarity = widget.clarity.clamp(0.0, 100.0);
    final dehaze = widget.dehaze.clamp(-100.0, 100.0);
    final blank = _blankImage();
    final intermediates = <ui.Image>[];

    // Uniforms and samplers every pass shares
    final common = <String, double>{
      'canvasW': w.toDouble(),
      'canvasH': h.toDouble(),
      'clarityStrength': 0.8 * clarity / 100.0,
    };
    ui.Image low = blank;
    ui.Image rim = blank;
    ui.Image light = blank;

    ui.FragmentShader shader(int pass, Size out, Map<String, double> values,
        {ui.Image? image, ui.Image? weight}) {
      final s = _program!.fragmentShader();
      final all = <String, double>{
        'crPass': pass.toDouble(),
        'inW': w.toDouble(),
        'inH': h.toDouble(),
        'inComps': 1.0,
        'outW': w.toDouble(),
        'cell': 1.0,
        'lowW': 1.0,
        'lowH': 1.0,
        'adjWeight': 1.0,
        ...common,
        ...values,
      };
      s.setFloat(0, out.width);
      s.setFloat(1, out.height);
      var i = 2;
      for (final name in _uniformNames) {
        s.setFloat(i++, all[name] ?? 0.0);
      }
      s.setImageSampler(0, src);
      s.setImageSampler(1, image ?? blank);
      s.setImageSampler(2, low);
      s.setImageSampler(3, rim);
      s.setImageSampler(4, light);
      s.setImageSampler(5, weight ?? blank);
      return s;
    }

    // An intermediate pass: comps values of an outW x outH grid, side by side
    ui.Image pass(int pass, int comps, int outW, int outH,
        Map<String, double> values, {ui.Image? image}) {
      final width = outW * comps;
      final s = shader(pass, Size(width.toDouble(), outH.toDouble()),
          {'outW': outW.toDouble(), ...values},
          image: image);
      final recorder = ui.PictureRecorder();
      Canvas(recorder).drawRect(
        Rect.fromLTWH(0, 0, width.toDouble(), outH.toDouble()),
        Paint()
          ..shader = s
          ..blendMode = BlendMode.src,
      );
      final picture = recorder.endRecording();
      final result = picture.toImageSync(width, outH);
      picture.dispose();
      s.dispose();
      intermediates.add(result);
      return result;
    }

    // Clarity: Y' = Y + 0.8 * amount / 100 * (Y - G(Y)) * w(Y), G a Gaussian
    // with sigma = the larger canvas side, computed on a luma grid of at most
    // 64 texels a side (the blur is far wider than a grid cell)
    if (clarity > 0.0) {
      final cell = (math.max(w, h) / 64.0).ceil().clamp(1, 64);
      final lowW = (w + cell - 1) ~/ cell;
      final lowH = (h + cell - 1) ~/ cell;
      final sigma = _threeBoxSigma(math.max(w, h).toDouble()) / cell;
      final radius = math.min(63.0, (4.0 * sigma).ceilToDouble());
      final grid = {
        'inW': lowW.toDouble(),
        'inH': lowH.toDouble(),
        'sigma': sigma,
        'radius': radius,
      };
      final down = pass(_passDownLuma, 1, lowW, lowH, {'cell': cell.toDouble()});
      final blurH = pass(_passBlur, 1, lowW, lowH, {...grid, 'dirX': 1.0},
          image: down);
      low = pass(_passBlur, 1, lowW, lowH, {...grid, 'dirX': 0.0},
          image: blurH);
      common['cell'] = cell.toDouble();
      common['lowW'] = lowW.toDouble();
      common['lowH'] = lowH.toDouble();
    }

    final finalValues = <String, double>{};
    ui.Image? coefficients;
    if (dehaze != 0.0) {
      // Atmospheric light from the dark channel of the clarity result; the
      // last reduction (or the dark pass of a 1 x 1 canvas) is 4 x 1 texels
      light = pass(_passDark, 4, w, h, const {});
      const reduceBlock = 8;
      var inW = w;
      var inH = h;
      while (inW > 1 || inH > 1) {
        final outW = (inW + reduceBlock - 1) ~/ reduceBlock;
        final outH = (inH + reduceBlock - 1) ~/ reduceBlock;
        light = pass(_passReduce, 4, outW, outH, {
          'inW': inW.toDouble(),
          'inH': inH.toDouble(),
          'inComps': 4.0,
        }, image: light);
        inW = outW;
        inH = outH;
      }

      final a = dehaze / 100.0;
      if (dehaze > 0.0) {
        // Darken-only rim step, then dark channel prior haze removal with a
        // guided-filter refined transmission
        final rimSigma = _threeBoxSigma(13.0);
        final rimRadius = math.min(63.0, (4.0 * rimSigma).ceilToDouble());
        final rimH = pass(_passBlur, 1, w, h, {
          'lumaIn': 1.0,
          'dirX': 1.0,
          'sigma': rimSigma,
          'radius': rimRadius,
        });
        rim = pass(_passBlur, 1, w, h,
            {'dirX': 0.0, 'sigma': rimSigma, 'radius': rimRadius},
            image: rimH);
        common['rimStrength'] = 1.4 * a * a;
        final trans = pass(_passTrans, 4, w, h, {
          'strength': math.min(0.97, math.sqrt(a)),
          'expo': 1.4 * (1.0 - a),
        });
        const guidedRadius = 20.0;
        final boxH = pass(_passBox, 4, w, h,
            {'inComps': 4.0, 'dirX': 1.0, 'radius': guidedRadius},
            image: trans);
        final boxV = pass(_passBox, 4, w, h,
            {'inComps': 4.0, 'dirX': 0.0, 'radius': guidedRadius},
            image: boxH);
        final coef = pass(_passCoef, 2, w, h,
            {'inComps': 4.0, 'eps': 0.0007}, image: boxV);
        final coefH = pass(_passBox, 2, w, h,
            {'inComps': 2.0, 'dirX': 1.0, 'radius': guidedRadius},
            image: coef);
        coefficients = pass(_passBox, 2, w, h,
            {'inComps': 2.0, 'dirX': 0.0, 'radius': guidedRadius},
            image: coefH);
        finalValues['inComps'] = 2.0;
        finalValues['finalMode'] = 1.0;
      } else {
        // Haze added towards A, less on saturated colours
        finalValues['strength'] = 1.08 * -a;
        finalValues['finalMode'] = 2.0;
      }
    }

    // Weight the result by the raster mask and clipping-base coverage (plus
    // the layer opacity), as the other adjustments
    finalValues['adjWeight'] = widget.opacity;
    finalValues['useWeightMask'] = _weight != null ? 1.0 : 0.0;
    final s = shader(_passFinal, size, finalValues,
        image: coefficients, weight: _weight);
    canvas.drawRect(Offset.zero & size, Paint()..shader = s);
    s.dispose();
    for (final image in intermediates) {
      image.dispose();
    }
  }

  @override
  Widget build(BuildContext context) {
    if (!_loaded || (widget.clarity <= 0.0 && widget.dehaze == 0.0)) {
      return widget.child;
    }
    return _PsdCameraRawSampler(_paint, child: widget.child);
  }
}

typedef _PsdCameraRawBuilder = void Function(
    ui.Image image, Size size, Canvas canvas);

// Rasterizes its child into a ui.Image every time it repaints and lets the
// builder paint the processed result instead (the technique of
// psd_adjustment.dart's _PsdSampler and package flutter_shaders'
// AnimatedSampler).
class _PsdCameraRawSampler extends SingleChildRenderObjectWidget {
  const _PsdCameraRawSampler(this.builder, {required Widget child})
      : super(child: child);

  final _PsdCameraRawBuilder builder;

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _RenderPsdCameraRawSampler(
          builder, MediaQuery.maybeOf(context)?.devicePixelRatio ?? 1.0);

  @override
  void updateRenderObject(
      BuildContext context, covariant _RenderPsdCameraRawSampler renderObject) {
    renderObject
      ..builder = builder
      ..devicePixelRatio =
          MediaQuery.maybeOf(context)?.devicePixelRatio ?? 1.0;
  }
}

class _RenderPsdCameraRawSampler extends RenderProxyBox {
  _RenderPsdCameraRawSampler(this._builder, this._devicePixelRatio);

  _PsdCameraRawBuilder _builder;
  set builder(_PsdCameraRawBuilder value) {
    if (identical(value, _builder)) {
      return;
    }
    _builder = value;
    markNeedsCompositedLayerUpdate();
  }

  double _devicePixelRatio;
  set devicePixelRatio(double value) {
    if (value == _devicePixelRatio) {
      return;
    }
    _devicePixelRatio = value;
    markNeedsCompositedLayerUpdate();
  }

  @override
  bool get alwaysNeedsCompositing => true;

  @override
  bool get isRepaintBoundary => true;

  @override
  OffsetLayer updateCompositedLayer(
      {required covariant _PsdCameraRawLayer? oldLayer}) {
    final layer = oldLayer ?? _PsdCameraRawLayer(_builder);
    layer
      ..callback = _builder
      ..size = size
      ..devicePixelRatio = _devicePixelRatio;
    return layer;
  }
}

class _PsdCameraRawLayer extends OffsetLayer {
  _PsdCameraRawLayer(this._callback);

  Size size = Size.zero;
  double devicePixelRatio = 1.0;

  _PsdCameraRawBuilder _callback;
  _PsdCameraRawBuilder get callback => _callback;
  set callback(_PsdCameraRawBuilder value) {
    if (identical(value, _callback)) {
      return;
    }
    _callback = value;
    markNeedsAddToScene();
  }

  ui.Image _buildChildScene(Rect rect, double pixelRatio) {
    final builder = ui.SceneBuilder();
    final transform = Matrix4.diagonal3Values(pixelRatio, pixelRatio, 1);
    builder.pushTransform(transform.storage);
    addChildrenToScene(builder);
    builder.pop();
    return builder.build().toImageSync(
          (pixelRatio * rect.width).ceil(),
          (pixelRatio * rect.height).ceil(),
        );
  }

  @override
  void addToScene(ui.SceneBuilder builder) {
    if (size.isEmpty) {
      return;
    }
    final image = _buildChildScene(offset & size, devicePixelRatio);
    final pictureRecorder = ui.PictureRecorder();
    final canvas = Canvas(pictureRecorder);
    try {
      callback(image, size, canvas);
    } finally {
      image.dispose();
    }
    final picture = pictureRecorder.endRecording();
    builder.addPicture(offset, picture);
  }
}
