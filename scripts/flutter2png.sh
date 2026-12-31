#!/usr/bin/env bash
set -euo pipefail

# Renders Flutter exports of QtPsd to PNG with `flutter test`.
#
#   flutter2png.sh <input_main_window.dart> <output.png>
#   flutter2png.sh --batch <jobs.tsv>
#   flutter2png.sh --prepare   (only create the cached template project)
#
# In batch mode every line of jobs.tsv is "<input.dart><TAB><output.png>";
# all exports are compiled into one capture project and rendered by a single
# `flutter test` run, one test per export, so the Flutter tool start-up, the
# kernel compile and the asset bundling are paid once instead of per export.
# Each export is rendered in a fresh widget tree exactly as in single mode.
# The exit status is 0 only when every export was captured; callers check
# which output files exist and capture the missing ones on their own.

usage() {
  echo "Usage: $0 <input_main_window.dart> <output.png>" >&2
  echo "       $0 --batch <jobs.tsv>" >&2
  echo "       $0 --prepare" >&2
  exit 2
}

inputs=()
outputs=()
prepare_only=0
if [[ "${1:-}" == "--prepare" ]]; then
  [[ $# -eq 1 ]] || usage
  prepare_only=1
elif [[ "${1:-}" == "--batch" ]]; then
  [[ $# -eq 2 ]] || usage
  [[ -f "$2" ]] || { echo "Batch job list is missing: $2" >&2; exit 1; }
  while IFS=$'\t' read -r job_in job_out || [[ -n "${job_in}" ]]; do
    [[ -z "${job_in}" ]] && continue
    if [[ -z "${job_out:-}" ]]; then
      echo "Batch job line has no output path: ${job_in}" >&2
      exit 1
    fi
    inputs+=("$(realpath -m "${job_in}")")
    outputs+=("$(realpath -m "${job_out}")")
  done <"$2"
  if [[ ${#inputs[@]} -eq 0 ]]; then
    echo "Batch job list is empty: $2" >&2
    exit 1
  fi
else
  [[ $# -ge 2 ]] || usage
  inputs+=("$(realpath -m "$1")")
  outputs+=("$(realpath -m "$2")")
fi

for input_dart in ${inputs[@]+"${inputs[@]}"}; do
  if [[ ! -f "${input_dart}" ]]; then
    echo "Flutter entry file is missing: ${input_dart}" >&2
    exit 1
  fi
done

if ! command -v flutter >/dev/null 2>&1; then
  echo "flutter command is not found" >&2
  exit 1
fi

work_dir="$(mktemp -d "${TMPDIR:-/tmp}/qtpsd-flutter-XXXXXX")"
log_file="${work_dir}/flutter.log"
pub_timeout_seconds="${QTPSD_FLUTTER_PUB_TIMEOUT:-180}"
test_timeout_seconds="${QTPSD_FLUTTER_TEST_TIMEOUT:-240}"
# A batch run gets the single-capture budget plus a share per extra export
batch_timeout_seconds=$(( test_timeout_seconds + (${#inputs[@]} - 1) * ${QTPSD_FLUTTER_TEST_TIMEOUT_PER_CAPTURE:-5} ))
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
[[ "${prepare_only}" -eq 0 ]] || exit 0

cp -a "${template_dir}/." "${work_dir}/"
rm -rf "${work_dir}/assets"
mkdir -p "${work_dir}/assets/images"
shader_files=()
: >"${work_dir}/outputs.txt"
imports=""
captures=""
for i in "${!inputs[@]}"; do
  input_dart="${inputs[$i]}"
  output_png="${outputs[$i]}"
  export_dir="$(dirname "${input_dart}")"
  entry_file="$(basename "${input_dart}")"
  # Every export lives in its own library directory and asset directory, so
  # files and images of different exports cannot collide.
  lib_dir="${work_dir}/lib/e${i}"
  mkdir -p "${lib_dir}/assets/images"
  cp -a "${export_dir}/." "${lib_dir}/"
  ln -s "${lib_dir}/assets/images" "${work_dir}/assets/images/e${i}"
  echo "    - assets/images/e${i}/" >>"${work_dir}/pubspec.yaml"
  mkdir -p "$(dirname "${output_png}")"
  printf '%s\n' "${output_png}" >>"${work_dir}/outputs.txt"

  while IFS= read -r dart_file; do
    # Generated Flutter exports can contain empty placeholder nodes:
    #   (
    #   ),
    # Remove them before compiling the temporary capture project.
    perl -0pi -e 's/^\h*\(\h*\n\h*\),\h*\n//mg' "${dart_file}"
    # Some exports emit a named-record literal where Flutter expects Decoration.
    perl -0pi -e 's/(\b(?:decoration|foregroundDecoration):\s*)\(/\1BoxDecoration(/g' "${dart_file}"
    # Point the export's asset keys at its own asset directory
    E="e${i}" perl -0pi -e 's{(["\x27])assets/images/}{$1assets/images/$ENV{E}/}g' "${dart_file}"
  done < <(find "${lib_dir}" -type f -name '*.dart' | sort)

  # Exports with adjustment layers, non-native blend modes, diamond gradient
  # fills or bevels ship fragment shaders that must be declared in the pubspec so
  # impellerc compiles them into the bundle. Every export ships the same shader sources.
  for shader in psd_adjustment.frag psd_blend.frag psd_camera_raw.frag psd_diamond.frag psd_bevel.frag; do
    if [[ -f "${lib_dir}/shaders/${shader}" && ! -f "${work_dir}/shaders/${shader}" ]]; then
      mkdir -p "${work_dir}/shaders"
      cp "${lib_dir}/shaders/${shader}" "${work_dir}/shaders/"
      shader_files+=("${shader}")
    fi
  done

  imports+="import 'package:qtpsd_capture/e${i}/${entry_file}' as e${i};"$'\n'
  captures+="  test('capture export ${i}', () => _capture(${i}, () => e${i}.MainWindow()));"$'\n'
done
if [[ ${#shader_files[@]} -gt 0 ]]; then
  echo "  shaders:" >>"${work_dir}/pubspec.yaml"
  for shader in "${shader_files[@]}"; do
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
${imports}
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

Future<void> _capture(int index, Widget Function() build) async {
  final boundaryKey = GlobalKey();

  runApp(
    MaterialApp(
      // A new key per export gives every capture a fresh widget tree
      key: ValueKey<int>(index),
      debugShowCheckedModeBanner: false,
      home: Material(
        child: Center(
          // UnconstrainedBox lets the exported widget lay out at its
          // natural size even when it exceeds the 800x600 test viewport,
          // so large canvases are captured at full resolution.
          child: UnconstrainedBox(
            child: RepaintBoundary(
              key: boundaryKey,
              child: build(),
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

  final outList = const String.fromEnvironment('QTPSD_OUT_LIST');
  if (outList.isEmpty) {
    fail('QTPSD_OUT_LIST is not set');
  }

  final outFile = File(File(outList).readAsLinesSync()[index]);
  outFile.parent.createSync(recursive: true);
  outFile.writeAsBytesSync(bytes!.buffer.asUint8List(), flush: true);
  expect(bytes.lengthInBytes, greaterThan(0));
}

void main() {
  WidgetsFlutterBinding.ensureInitialized();

  setUpAll(_loadFonts);

${captures}}
DART

if ! (
  cd "${work_dir}"
  export FLUTTER_SUPPRESS_ANALYTICS=true
  export PUB_ENVIRONMENT=bot.cli
  timeout "${batch_timeout_seconds}" flutter test --no-pub test_capture.dart \
    --dart-define=QTPSD_OUT_LIST="${work_dir}/outputs.txt" \
    >"${log_file}" 2>&1
); then
  if [[ ${#inputs[@]} -eq 1 ]]; then
    echo "Flutter capture failed: ${inputs[0]}" >&2
  else
    echo "Flutter capture failed for at least one of ${#inputs[@]} exports" >&2
  fi
  keep_work_dir=1
  echo "Temporary capture project is kept at: ${work_dir}" >&2
  tail -n 200 "${log_file}" >&2 || true
  exit 1
fi
