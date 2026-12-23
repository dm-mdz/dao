// GUI 3-Mirror E2E Template (Flutter Desktop / Mobile / Tablet)
// Canonical rule: yong/code-flow/shu/public/shu-code-e2e-penetration.md
//
// Copy into your Flutter project's integration_test/ directory, wire your
// Key / SemanticsLabel finders and real-store cold reload callback, and print
// the 3-field gui_3mirror_receipt at the end of the suite.

import 'dart:convert';
import 'dart:ui' show PlatformDispatcher;

import 'package:flutter/foundation.dart' show FlutterError, FlutterErrorDetails;
import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';

class GuiMirrorErrorRecord {
  GuiMirrorErrorRecord({
    required this.kind,
    required this.message,
  });

  final String kind;
  final String message;

  Map<String, Object?> toJson() => <String, Object?>{
        'kind': kind,
        'message': message,
      };
}

class GuiMirrorMetrics {
  int deadButtons = 0;
  int consoleRpcErrors = 0;
  int reloadRoundtripDone = 0;
  int reloadRoundtripTotal = 0;
  final List<GuiMirrorErrorRecord> errors = <GuiMirrorErrorRecord>[];
  final List<Map<String, Object?>> checks = <Map<String, Object?>>[];

  Map<String, Object?> toJson() => <String, Object?>{
        'runner': 'flutter',
        'dead_buttons': deadButtons,
        'console_rpc_errors': consoleRpcErrors,
        'reload_roundtrip': '$reloadRoundtripDone/$reloadRoundtripTotal',
        'errors': errors.map((e) => e.toJson()).toList(),
        'checks': checks,
      };

  String toPrettyJson() => const JsonEncoder.withIndent('  ').convert(toJson());
}

/// Reusable 3-Mirror Harness for Flutter integration_test / widget E2E.
/// All taps MUST target Widget tree keys or semantics (never tapAt raw Offset).
class GuiThreeMirrorHarness {
  GuiThreeMirrorHarness({GuiMirrorMetrics? metrics})
      : metrics = metrics ?? GuiMirrorMetrics();

  final GuiMirrorMetrics metrics;
  void Function(FlutterErrorDetails)? _prevFlutterOnError;
  bool Function(Object, StackTrace)? _prevPlatformOnError;
  bool _errorMirrorInstalled = false;

  /// Mirror 2: Hook FlutterError.onError and PlatformDispatcher.instance.onError.
  /// Always call restoreErrorMirror() in tearDown() to avoid polluting sibling tests.
  void installErrorMirror({
    bool Function(GuiMirrorErrorRecord record)? allowError,
  }) {
    if (_errorMirrorInstalled) return;
    _prevFlutterOnError = FlutterError.onError;
    _prevPlatformOnError = PlatformDispatcher.instance.onError;
    _errorMirrorInstalled = true;

    FlutterError.onError = (FlutterErrorDetails details) {
      final record = GuiMirrorErrorRecord(
        kind: 'flutter_error',
        message: details.exceptionAsString(),
      );
      if (allowError == null || !allowError(record)) {
        metrics.errors.add(record);
        metrics.consoleRpcErrors = metrics.errors.length;
      }
      _prevFlutterOnError?.call(details);
    };

    PlatformDispatcher.instance.onError = (Object error, StackTrace stack) {
      final record = GuiMirrorErrorRecord(
        kind: 'platform_error',
        message: '$error',
      );
      if (allowError == null || !allowError(record)) {
        metrics.errors.add(record);
        metrics.consoleRpcErrors = metrics.errors.length;
      }
      if (_prevPlatformOnError != null) {
        return _prevPlatformOnError!(error, stack);
      }
      return false;
    };
  }

  void restoreErrorMirror() {
    if (!_errorMirrorInstalled) return;
    FlutterError.onError = _prevFlutterOnError;
    PlatformDispatcher.instance.onError = _prevPlatformOnError;
    _prevFlutterOnError = null;
    _prevPlatformOnError = null;
    _errorMirrorInstalled = false;
  }

  /// Mirror 2 (API / RPC hook): Feed real HTTP/RPC responses from your client interceptor.
  /// Safely skips 204/304/null bodies and flags HTTP >= 400 or jsonBody['ok'] == false.
  void observeApiResponse({
    required int statusCode,
    Map<String, Object?>? jsonBody,
    String endpoint = '',
    bool allowError = false,
  }) {
    if (allowError) return;
    if (statusCode >= 400) {
      metrics.errors.add(GuiMirrorErrorRecord(
        kind: 'http_error',
        message: 'HTTP $statusCode $endpoint',
      ));
      metrics.consoleRpcErrors = metrics.errors.length;
      return;
    }
    if (statusCode == 204 || statusCode == 304 || jsonBody == null) return;
    if (jsonBody['ok'] == false) {
      final detail = jsonBody['error'] ?? jsonBody['message'] ?? 'ok:false';
      metrics.errors.add(GuiMirrorErrorRecord(
        kind: 'rpc_ok_false',
        message: 'RPC ok:false $endpoint: $detail',
      ));
      metrics.consoleRpcErrors = metrics.errors.length;
    }
  }

  String _snapshotWidgetTree(WidgetTester tester) {
    final texts = tester
        .widgetList<Text>(find.byType(Text))
        .map((w) => w.data ?? w.textSpan?.toPlainText() ?? '')
        .join('|');
    final editableCount = find.byType(EditableText).evaluate().length;
    final allCount = find.byType(Widget).evaluate().length;
    return '$allCount:$editableCount:$texts';
  }

  /// Mirror 1: Zero Silent Dead Buttons.
  /// Targets Widget tree Finder (find.byKey / find.bySemanticsLabel) and asserts an
  /// observable side-effect within effectTimeout (default 500ms, never <= 0).
  Future<void> tapWithEffectMirror(
    WidgetTester tester,
    Finder finder, {
    required String label,
    Duration effectTimeout = const Duration(milliseconds: 500),
    Duration pollStep = const Duration(milliseconds: 50),
    bool Function()? checkEffect,
  }) async {
    if (effectTimeout <= Duration.zero) {
      fail('[Mirror1:InvalidConfig] effectTimeout must be > 0 for "$label"');
    }
    expect(finder, findsOneWidget, reason: 'Control "$label" must exist in Widget tree');

    final before = _snapshotWidgetTree(tester);
    await tester.tap(finder);

    var elapsed = Duration.zero;
    var observed = false;
    while (elapsed <= effectTimeout) {
      await tester.pump(pollStep);
      elapsed += pollStep;
      if (checkEffect != null && checkEffect()) {
        observed = true;
        break;
      }
      if (_snapshotWidgetTree(tester) != before) {
        observed = true;
        break;
      }
    }

    if (!observed) {
      metrics.deadButtons += 1;
      metrics.checks.add(<String, Object?>{
        'mirror': 'dead_buttons',
        'label': label,
        'passed': false,
      });
      fail(
        '[Mirror1:DeadButton] No observable side-effect within '
        '${effectTimeout.inMilliseconds}ms for "$label"',
      );
    }

    metrics.checks.add(<String, Object?>{
      'mirror': 'dead_buttons',
      'label': label,
      'passed': true,
    });
  }

  /// Mirror 3: Cold-Reload Persistence Round-Trip.
  /// Mutates state, asserts non-empty server ID, invokes onColdReload(), and verifies.
  Future<String> verifyReloadPersistence({
    required String label,
    required Future<void> Function() mutate,
    required Future<String?> Function() readServerId,
    required Future<void> Function() onColdReload,
    required Future<bool> Function(String serverId) verifyAfterReload,
  }) async {
    metrics.reloadRoundtripTotal += 1;
    await mutate();

    final serverId = (await readServerId())?.trim() ?? '';
    if (serverId.isEmpty) {
      metrics.checks.add(<String, Object?>{
        'mirror': 'reload_roundtrip',
        'label': label,
        'passed': false,
        'reason': 'missing_server_id',
      });
      fail('[Mirror3:MissingServerId] Mutation "$label" returned empty server ID');
    }

    await onColdReload();
    final persisted = await verifyAfterReload(serverId);
    if (!persisted) {
      metrics.checks.add(<String, Object?>{
        'mirror': 'reload_roundtrip',
        'label': label,
        'server_id': serverId,
        'passed': false,
        'reason': 'lost_after_reload',
      });
      fail('[Mirror3:ReloadLost] State for "$label" (id=$serverId) did not survive reload');
    }

    metrics.reloadRoundtripDone += 1;
    metrics.checks.add(<String, Object?>{
      'mirror': 'reload_roundtrip',
      'label': label,
      'server_id': serverId,
      'passed': true,
    });
    return serverId;
  }

  // LINT.IfChange(gui_3mirror_receipt)
  String formatGuiReceipt({String artifact = 'none'}) {
    return 'gui_3mirror_receipt: '
        'dead_buttons=${metrics.deadButtons} | '
        'console_rpc_errors=${metrics.consoleRpcErrors} | '
        'reload_roundtrip=${metrics.reloadRoundtripDone}/${metrics.reloadRoundtripTotal} | '
        'runner=flutter | '
        'artifact=$artifact';
  }
  // LINT.ThenChange(yong/code-flow/shu/public/shu-code-e2e-penetration.md:gui_3mirror_receipt, yong/code-flow/qi/public/templates/gui_e2e_mirrors.mjs:gui_3mirror_receipt)

  void assertReceiptClean() {
    expect(metrics.deadButtons, 0, reason: 'Mirror 1 failed: dead_buttons != 0');
    expect(metrics.consoleRpcErrors, 0, reason: 'Mirror 2 failed: console_rpc_errors != 0');
    expect(
      metrics.reloadRoundtripDone,
      metrics.reloadRoundtripTotal,
      reason: 'Mirror 3 failed: reload_roundtrip incomplete',
    );
  }
}

/// Example integration_test entry point (replace MyApp / Key names with your app).
///
/// void main() {
///   final harness = GuiThreeMirrorHarness();
///   setUp(() => harness.installErrorMirror());
///   tearDown(() => harness.restoreErrorMirror());
///
///   testWidgets('interactive GUI 3-mirror smoke', (WidgetTester tester) async {
///     await tester.pumpWidget(const MyApp());
///     await harness.tapWithEffectMirror(
///       tester,
///       find.byKey(const Key('btn_create_item')),
///       label: 'create-item',
///     );
///     await harness.verifyReloadPersistence(
///       label: 'create-item-persist',
///       mutate: () async {},
///       readServerId: () async => readLatestServerIdFromStore(),
///       onColdReload: () async {
///         await tester.pumpWidget(const SizedBox.shrink());
///         await tester.pumpAndSettle();
///         await tester.pumpWidget(const MyApp());
///         await tester.pumpAndSettle();
///       },
///       verifyAfterReload: (String id) async => find.textContaining(id).evaluate().isNotEmpty,
///     );
///     harness.assertReceiptClean();
///     debugPrint(harness.formatGuiReceipt(artifact: 'flutter_e2e_report.json:<sha12>'));
///   });
/// }
