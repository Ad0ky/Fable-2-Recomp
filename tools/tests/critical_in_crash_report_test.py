"""Port 2594 (MPayne3-nx, 2026-12-30): with every log off a stop's reason reaches rex_crash.log: critical lines go to stderr, which is kept in
memory then and copied into the report; a bad call's lines are critical and come before the stop.
Run: python tools/tests/critical_in_crash_report_test.py (exit 0: all pass)"""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)


def read(name):
    return (ROOT / name).read_text(encoding='utf-8').replace('\r\n', '\n')


def body(text, head):
    at = text.index(head)
    return text[at:text.index('\n}\n', at)]


log = read('sdk/src/core/logging.cpp')
init = body(log, 'void InitLogging(const LogConfig& config) {')
check(init.index('const bool every_level_off') < init.index('g_critical_sink = std::make_shared') < init.index('entry.logger = CreateCategoryLogger('),
      'the sink is there before the loggers are made')
made = re.search(r'if \(([^\n]*)\)\n\s*g_critical_sink = std::make_shared', init).group(1)
for want in ('every_level_off', 'RexSwitchStderrToFile', 'REXCVAR_GET(log_critical_in_crash_report)'):
    check(want in made, 'the sink without ' + want)
create = body(log, 'std::shared_ptr<spdlog::logger> CreateCategoryLogger(')
check(create.index('if (g_critical_sink)') < create.index('BuildCategorySinks(') and create.index('level::critical') < create.index('async_logger'),
      'a category made later, or an async log')
check('g_critical_sink.reset();' in body(log, 'void ShutdownLogging() {'), 'the shutdown')
hooks = read('sdk/src/ui/switch_crash_hooks.c')
check('if (!g_rex_stderr_to_file) {\n        RexStderrKeep(ptr, len);' in hooks, 'stderr is not kept with the logs off')
report = body(read('sdk/src/core/exception_handler_switch.cpp'), 'extern "C" void RexSwitchCrashLog(')
check(report.index('WriteCrashFile(recent, recent_len)') < report.index('sbrk(0)') < report.index('turn.Give()'), 'the lock of sbrk before the rest is on the card')
trap = body(read('sdk/src/system/function_dispatcher.cpp'), 'static void InvalidFunctionTrap(')
gives = body(read('sdk/src/system/function_dispatcher.cpp'), 'static void LogGuestThread(')  # (ports 2395 and 2436: the lines are its)
check('REXLOG_ERROR(' not in trap + gives, 'a line of a bad call that a release drops')
check(len(re.findall(r'REXLOG_CRITICAL\(', gives)) >= 4 and trap.index('LogGuestThread(') < trap.index('REX_FATAL('), 'the lines of a bad call')
check('GuestWordsAround(r.value, readable, read)' in gives and 'QueryProtect(address, &protect)' in gives, 'the object is read unasked')
check('REXLOG_CRITICAL("[FATAL] "' in read('sdk/include/rex/logging/assert.h'), 'REX_FATAL is not a critical line')
print('\n'.join(bad) or 'the last words are in the report')
sys.exit(1 if bad else 0)
