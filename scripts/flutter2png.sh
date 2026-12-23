#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 2 ]]; then
  echo "Usage: $0 <input_main_window.dart> <output.png>" >&2
  exit 2
fi

input_dart="$(realpath -m "$1")"
output_png="$(realpath -m "$2")"

if [[ ! -f "${input_dart}" ]]; then
  echo "Flutter entry file is missing: ${input_dart}" >&2
  exit 1
fi

if ! command -v flutter >/dev/null 2>&1; then
  echo "flutter command is not found" >&2
  exit 1
fi

export_dir="$(dirname "${input_dart}")"
entry_file="$(basename "${input_dart}")"

work_dir="$(mktemp -d "${TMPDIR:-/tmp}/qtpsd-flutter-XXXXXX")"
log_file="${work_dir}/flutter.log"
pub_timeout_seconds="${QTPSD_FLUTTER_PUB_TIMEOUT:-180}"
test_timeout_seconds="${QTPSD_FLUTTER_TEST_TIMEOUT:-240}"
keep_work_dir=0

cleanup() {
  if [[ "${keep_work_dir}" -eq 0 ]]; then
    rm -rf "${work_dir}"
  fi
}
trap cleanup EXIT

# The project scaffold (pubspec, resolved packages in .dart_tool) is identical
# for every capture, so it is created once per Flutter version and cached.
# Each invocation works on its own copy of it, which keeps concurrent captures
# independent; only lib/, assets/ and the shader entries differ per export.
flutter_bin="$(readlink -f "$(command -v flutter)")"
flutter_root="$(dirname "$(dirname "${flutter_bin}")")"
flutter_version="$(sed -n 's/.*"frameworkVersion": *"\([^"]*\)".*/\1/p' "${flutter_root}/bin/cache/flutter.version.json" 2>/dev/null | head -n 1)"
if [[ -z "${flutter_version}" ]]; then
  flutter_version="$(flutter --version 2>/dev/null | head -n 1 | tr -c 'A-Za-z0-9._-' '_')"
fi
# The template is trusted and executed by `flutter test`, so it lives in a
# directory only the current user can write (never a predictable path in /tmp).
template_root="${QTPSD_FLUTTER_TEMPLATE_DIR:-${XDG_CACHE_HOME:-${HOME:-}/.cache}/qtpsd-flutter-template}"
if [[ "${template_root}" == /.cache/* || "${template_root}" != /* ]]; then
  echo "Cannot determine a cache directory for the Flutter template" >&2
  exit 1
fi
template_dir="${template_root}/${flutter_version}"
mkdir -p -m 700 "${template_root}"
if [[ -L "${template_root}" || ! -d "${template_root}" || ! -O "${template_root}" ]]; then
  echo "Flutter template directory is not a directory owned by you: ${template_root}" >&2
  exit 1
fi
template_mode="$(stat -c %a "${template_root}")"
if (( (8#${template_mode}) & 8#022 )); then
  echo "Flutter template directory is writable by others: ${template_root}" >&2
  exit 1
fi

create_template() {
  local tmp
  tmp="$(mktemp -d "${template_root}/new-XXXXXX")"
  mkdir -p "${tmp}/lib" "${tmp}/assets/images"
  cat >"${tmp}/pubspec.yaml" <<'YAML'
name: qtpsd_capture
description: Temporary project for QtPsd screenshot capture
publish_to: "none"
environment:
  sdk: ">=3.3.0 <4.0.0"
dependencies:
  flutter:
    sdk: flutter
dev_dependencies:
  flutter_test:
    sdk: flutter
flutter:
  uses-material-design: true
  assets:
    - assets/images/
YAML
  if ! (
    cd "${tmp}"
    export FLUTTER_SUPPRESS_ANALYTICS=true
    export PUB_ENVIRONMENT=bot.cli
    timeout "${pub_timeout_seconds}" flutter pub get
    # Warm build/test_cache (the compiled Flutter framework), which every
    # capture copy then reuses instead of recompiling it.
    mkdir -p test
    cat >test/warm_test.dart <<'DART'
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';

void main() {
  testWidgets('warm', (tester) async {
    await tester.pumpWidget(const MaterialApp(home: Material()));
  });
}
DART
    timeout "${test_timeout_seconds}" flutter test --no-pub test/warm_test.dart
    rm -rf test
  ) >"${log_file}" 2>&1; then
    rm -rf "${tmp}"
    return 1
  fi
  mv "${tmp}" "${template_dir}"
}

# Serialise template creation; capture copies need no lock afterwards.
{
  flock 9
  if [[ ! -f "${template_dir}/.dart_tool/package_config.json" ]]; then
    rm -rf "${template_dir}"
    create_template || {
      echo "Flutter pub get failed while creating the capture template" >&2
      keep_work_dir=1
      tail -n 200 "${log_file}" >&2 || true
      exit 1
    }
  fi
} 9>"${template_root}/${flutter_version}.lock"

cp -a "${template_dir}/." "${work_dir}/"
mkdir -p "${work_dir}/lib/export/assets/images"
cp -a "${export_dir}/." "${work_dir}/lib/export/"
rm -rf "${work_dir}/assets"
mkdir -p "${work_dir}/assets"
ln -s "${work_dir}/lib/export/assets/images" "${work_dir}/assets/images"
mkdir -p "$(dirname "${output_png}")"

# Generated Flutter exports can contain empty placeholder nodes:
#   (
#   ),
# Remove them before compiling the temporary capture project.
while IFS= read -r dart_file; do
  perl -0pi -e 's/^\h*\(\h*\n\h*\),\h*\n//mg' "${dart_file}"
  # Some exports emit a named-record literal where Flutter expects Decoration.
  perl -0pi -e 's/(\b(?:decoration|foregroundDecoration):\s*)\(/\1BoxDecoration(/g' "${dart_file}"
done < <(find "${work_dir}/lib/export" -type f -name '*.dart' | sort)

# Exports with adjustment layers or non-native blend modes ship fragment
# shaders that must be declared in the pubspec so impellerc compiles them
# into the bundle
shader_files=()
for shader in psd_adjustment.frag psd_blend.frag; do
  if [[ -f "${work_dir}/lib/export/shaders/${shader}" ]]; then
    shader_files+=("${shader}")
  fi
done
if [[ ${#shader_files[@]} -gt 0 ]]; then
  mkdir -p "${work_dir}/shaders"
  echo "  shaders:" >>"${work_dir}/pubspec.yaml"
  for shader in "${shader_files[@]}"; do
    cp "${work_dir}/lib/export/shaders/${shader}" "${work_dir}/shaders/"
    echo "    - shaders/${shader}" >>"${work_dir}/pubspec.yaml"
  done
fi

cat >"${work_dir}/test_capture.dart" <<DART
import 'dart:io';
import 'dart:typed_data';
import 'dart:ui' as ui;
import 'package:flutter/material.dart';
import 'package:flutter/rendering.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:qtpsd_capture/export/${entry_file}' as exported;

Future<void> _loadFonts() async {
  final fontFiles = [
    '/usr/share/fonts/truetype/roboto/unhinted/RobotoTTF/Roboto-Regular.ttf',
    '/usr/share/fonts/truetype/roboto/unhinted/RobotoTTF/Roboto-Bold.ttf',
    '/usr/share/fonts/truetype/roboto/unhinted/RobotoTTF/Roboto-Italic.ttf',
    '/usr/share/fonts/truetype/roboto/unhinted/RobotoTTF/Roboto-BoldItalic.ttf',
    '/usr/share/fonts/truetype/roboto/unhinted/RobotoTTF/Roboto-Light.ttf',
    '/usr/share/fonts/truetype/roboto/unhinted/RobotoTTF/Roboto-Medium.ttf',
    '/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf',
    '/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf',
    '/usr/share/fonts/truetype/noto/NotoSans-Italic.ttf',
    '/usr/share/fonts/truetype/noto/NotoSans-BoldItalic.ttf',
    '/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf',
    '/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf',
    '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf',
  ];
  for (final path in fontFiles) {
    final file = File(path);
    if (await file.exists()) {
      try {
        final bytes = await file.readAsBytes();
        await ui.loadFontFromList(Uint8List.fromList(bytes));
      } catch (_) {}
    }
  }
}

Future<void> _flushFrames() async {
  final binding = WidgetsBinding.instance;
  for (var i = 0; i < 8; i++) {
    binding.scheduleFrame();
    await binding.endOfFrame;
    await Future<void>.delayed(const Duration(milliseconds: 50));
  }
}

void main() {
  WidgetsFlutterBinding.ensureInitialized();

  test('capture exported MainWindow', () async {
    await _loadFonts();

    final boundaryKey = GlobalKey();

    runApp(
      MaterialApp(
        debugShowCheckedModeBanner: false,
        home: Material(
          child: Center(
            // UnconstrainedBox lets the exported widget lay out at its
            // natural size even when it exceeds the 800x600 test viewport,
            // so large canvases are captured at full resolution.
            child: UnconstrainedBox(
              child: RepaintBoundary(
                key: boundaryKey,
                child: exported.MainWindow(),
              ),
            ),
          ),
        ),
      ),
    );

    await _flushFrames();

    final context = boundaryKey.currentContext;
    if (context == null) {
      fail('Failed to find capture boundary context');
    }

    final boundary = context!.findRenderObject() as RenderRepaintBoundary;
    if (boundary.size.isEmpty) {
      fail('Rendered Flutter widget has empty size');
    }

    final image = await boundary.toImage(pixelRatio: 1.0);
    final bytes = await image.toByteData(format: ui.ImageByteFormat.png);
    image.dispose();
    if (bytes == null) {
      fail('Failed to encode Flutter screenshot as PNG');
    }

    final outPath = const String.fromEnvironment('QTPSD_OUT_PNG');
    if (outPath.isEmpty) {
      fail('QTPSD_OUT_PNG is not set');
    }

    final outFile = File(outPath);
    outFile.parent.createSync(recursive: true);
    outFile.writeAsBytesSync(bytes!.buffer.asUint8List(), flush: true);
    expect(bytes.lengthInBytes, greaterThan(0));
  });
}
DART

if ! (
  cd "${work_dir}"
  export FLUTTER_SUPPRESS_ANALYTICS=true
  export PUB_ENVIRONMENT=bot.cli
  timeout "${test_timeout_seconds}" flutter test --no-pub test_capture.dart \
    --dart-define=QTPSD_OUT_PNG="${output_png}" \
    >"${log_file}" 2>&1
); then
  echo "Flutter capture failed: ${input_dart}" >&2
  keep_work_dir=1
  echo "Temporary capture project is kept at: ${work_dir}" >&2
  tail -n 200 "${log_file}" >&2 || true
  exit 1
fi
