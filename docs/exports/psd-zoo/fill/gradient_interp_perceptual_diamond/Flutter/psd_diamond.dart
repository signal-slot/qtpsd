import 'dart:math' as math;
import 'dart:ui' as ui;

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

// A Photoshop diamond gradient fill, which no Flutter Gradient expresses,
// drawn natively at run time by shaders/psd_diamond.frag (list it under
// `shaders:` in pubspec.yaml). Only the gradient's colour ramp is an asset
// (lutAsset, one texel per step); the diamond itself is computed per pixel.
//
// Fills `path` (the whole box when null). Put it in a Stack filling the
// layer box.
class PsdDiamondGradient extends StatefulWidget {
  const PsdDiamondGradient({
    super.key,
    required this.lutAsset,
    required this.center,
    required this.angle,
    required this.extent,
    this.scale = const Offset(1, 1),
    this.dither = false,
    this.path,
  });

  final String lutAsset;

  /// Gradient centre in document pixels from the layer's top left
  final Offset center;

  /// Gradient angle in degrees, counter-clockwise
  final double angle;

  /// Distance |x| + |y| from the first to the last colour, in document pixels
  final double extent;

  /// Logical pixels per document pixel
  final Offset scale;
  final bool dither;

  /// The filled outline in logical pixels
  final Path? path;

  @override
  State<PsdDiamondGradient> createState() => _PsdDiamondGradientState();
}

class _PsdDiamondGradientState extends State<PsdDiamondGradient> {
  static Future<ui.FragmentProgram>? _program;
  static final Map<String, Future<ui.Image>> _cache = {};

  ui.FragmentProgram? _loadedProgram;
  ui.Image? _lut;

  static Future<ui.Image> _decode(String asset) async {
    final data = await rootBundle.load(asset);
    final codec = await ui.instantiateImageCodec(data.buffer.asUint8List());
    final frame = await codec.getNextFrame();
    return frame.image;
  }

  Future<void> _load() async {
    final asset = widget.lutAsset;
    final ui.FragmentProgram program;
    final ui.Image lut;
    try {
      program = await (_program ??=
          ui.FragmentProgram.fromAsset('shaders/psd_diamond.frag'));
      lut = await (_cache[asset] ??= _decode(asset));
    } catch (e) {
      // The fill is left out; the rest of the layer still renders
      debugPrint('PsdDiamondGradient: failed to load $asset: $e');
      return;
    }
    if (!mounted || widget.lutAsset != asset) {
      return;
    }
    setState(() {
      _loadedProgram = program;
      _lut = lut;
    });
  }

  @override
  void initState() {
    super.initState();
    _load();
  }

  @override
  void didUpdateWidget(covariant PsdDiamondGradient oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.lutAsset != widget.lutAsset) {
      _lut = null;
      _load();
    }
  }

  @override
  Widget build(BuildContext context) {
    final program = _loadedProgram;
    final lut = _lut;
    if (program == null || lut == null) {
      return const SizedBox.shrink();
    }
    return IgnorePointer(
      child: CustomPaint(painter: _PsdDiamondPainter(program, lut, widget)),
    );
  }
}

class _PsdDiamondPainter extends CustomPainter {
  _PsdDiamondPainter(this.program, this.lut, this.fill);

  final ui.FragmentProgram program;
  final ui.Image lut;
  final PsdDiamondGradient fill;

  @override
  void paint(Canvas canvas, Size size) {
    final angle = fill.angle * math.pi / 180.0;
    // The float uniform order of shaders/psd_diamond.frag
    final values = [
      fill.scale.dx,
      fill.scale.dy,
      fill.center.dx,
      fill.center.dy,
      math.cos(angle),
      math.sin(angle),
      fill.extent,
      lut.width.toDouble(),
      fill.dither ? 1.0 : 0.0,
    ];
    final shader = program.fragmentShader();
    for (var i = 0; i < values.length; ++i) {
      shader.setFloat(i, values[i]);
    }
    shader.setImageSampler(0, lut);
    final paint = Paint()
      ..shader = shader
      ..isAntiAlias = true;
    final path = fill.path;
    if (path != null) {
      canvas.drawPath(path, paint);
    } else {
      canvas.drawRect(Offset.zero & size, paint);
    }
    shader.dispose();
  }

  @override
  bool shouldRepaint(covariant _PsdDiamondPainter oldDelegate) =>
      oldDelegate.program != program ||
      oldDelegate.lut != lut ||
      oldDelegate.fill != fill;
}
