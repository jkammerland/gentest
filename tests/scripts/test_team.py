"""Run the functions of a gentest::Team in every way that they can go right or wrong, and check what the test reports."""
from concurrent.futures import ThreadPoolExecutor
import contextlib
import ctypes
import os
from pathlib import Path
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import xml.etree.ElementTree as ET

from target_command import target_command

WINDOWS = os.name == "nt"
MODE = "GENTEST_PRIVATE_TEAM_MODE"
AT = " at tests/team/cases.hpp:N"


def misuse(text):
    return f"team         failed{AT}: {text}"


def check(text, macro="EXPECT_EQ"):
    return f"{macro:<12} failed{AT}: {text}"


def killed(number, name, status):
    return f"exited with status {status}" if WINDOWS else f"was killed by signal {number} ({name})"


ABORTED = killed(6, "Aborted" if sys.platform != "darwin" else "Abort trap: 6", "3")
KILLED = killed(9, "Killed" if sys.platform != "darwin" else "Killed: 9", "9")

PASSES = ["values", "nested_values", "large_values", "large_bytes", "workers", "barrier_again", "served_in_order", "several_teams"]
PASSES += ["converted_arguments", "inherits_nothing", "processes", "crash", "receiver_crashes", "async/one", "async/two", "many"]

# Everything that each failing test reports. One line that is missing or too many fails the check.
FAILS = {
    "async/fails": ["[waits_for_value] " + check("lhs=1, rhs=2")],
    "async/deadline": ["[fails_then_hangs] " + check("lhs=1, rhs=2")],
    # Rules 1, 4 and 5: causes and no consequences.
    "fails/logs": ["[prints_and_logs] " + check("lhs=1, rhs=2")],
    "fails/output_before_assert": ["[prints_and_asserts] " + check("lhs=1, rhs=2", "ASSERT_EQ")],
    "fails/file_before_assert": ["[writes_and_asserts] " + check("lhs=1, rhs=2", "ASSERT_EQ")],
    "fails/check": ["[check_fails] " + check("with a message; lhs=2, rhs=3")],
    "fails/exception": ["[throws] unexpected std::exception: thrown by a function"],
    "fails/assertion": ["[throws_assertion] nobody recorded this"],
    "fails/abort": [f"[aborts] {ABORTED} before its function returned"],
    "fails/exit": ["[exits] exited with status 0 before its function returned"],
    "fails/exit_code": ["[exits_with_code] exited with status 7 before its function returned"],
    "fails/negative_code": [f"[exits_with_negative_code] exited with status {-1 if WINDOWS else 255} before its function returned"],
    "fails/event_at_exit": [f"[event_at_exit] used event 'late'{AT} after its function had returned"],
    "fails/check_then_death": ["[fails_and_dies] " + check("lhs=1, rhs=2"), f"[fails_and_dies] {KILLED} before its function returned"],
    "fails/at_exit": [f"[fails_at_exit] {ABORTED} after its function had returned"],
    "fails/hang_at_exit": ["team: not finished after 5000 ms:\n  hangs_at_exit: returned, but its process has not ended"],
    "fails/status_at_exit": ["[changes_exit_status] exited with status 23 after its function had returned"],
    "fails/unexpected_crash": ["[crash] called gentest::crash(), but the test doesn't expect that. Use expect_crash()"],
    "fails/hang": ["team: not finished after 5000 ms:\n  hangs: running"],
    "fails/assert": ["[assert_fails] " + check("lhs=2, rhs=3", "ASSERT_EQ")],
    "fails/independent": ["[fails_first] " + check("lhs=1, rhs=2"), "[fails_second] " + check("lhs=3, rhs=4", "ASSERT_EQ")],
    "fails/killed_while_waiting": [f"[gives_its_id] {KILLED} before its function returned"],
    # Rule 2: mistakes in the test.
    "fails/never_run": [misuse("this team was never run, so it tested nothing")],
    "fails/failed_before_run": [check("lhs=1, rhs=2")],
    "fails/thrown_before_run": ["unexpected std::exception: thrown by the test"],
    "fails/large_arguments": [misuse("the arguments of 'takes_text' take 17825798 bytes. The limit is 16 MiB")],
    "fails/arguments_out_of_range": [
        misuse(f"argument {number} of 'takes_numbers' is out of range for its parameter") for number in range(2, 7)
    ],
    "fails/deep_argument": [misuse("the arguments of 'takes_chain' nest more than 100 levels of structs and containers")],
    "fails/empty": [misuse("nothing was added to the team")],
    "fails/run_twice": [misuse("a team runs once. Make a new one")],
    "fails/added_late": [misuse("'nothing' was added after run()")],
    "fails/nested": ["[nested] " + misuse("a function of a team can't run another team")],
    "fails/used_by_test": [misuse("events, channels and barriers work only in the functions that were added to the team")],
    "fails/mistakes": [
        misuse("'touches' was given an event, channel or barrier of another team"),
        misuse("the name of an event must be one line of 1 to 200 bytes"),
        misuse("channel 'no room' has no room for a value"),
        misuse("the timeout must be positive"),
        misuse("two processes are named 'twin'"),
        misuse("the name of a process must be one line of 1 to 200 bytes"),
        misuse("two events, channels or barriers are named 'same'"),
        misuse("nothing was added to the team"),
    ],
    # Rule 3: a wait that can't end.
    "fails/nobody_sets": [
        f"[waits_forever] waits for event 'never'{AT}, but nobody can end that wait:\n"
        f"  waits_forever: waiting for event 'never'{AT}\n  returns_early: returned\n  hangs: running"
    ],
    "fails/returned_cannot_help": [
        f"[waits_forever] waits for event 'never'{AT}, but nobody can end that wait:\n"
        f"  waits_forever: waiting for event 'never'{AT}\n  returns_slowly: returned"
    ],
    "fails/crash_before_set": [
        f"[waits_forever] waits for event 'never'{AT}, but nobody can end that wait:\n"
        f"  crashes_early: called gentest::crash()\n  waits_forever: waiting for event 'never'{AT}"
    ],
    "fails/deadlock": [
        f"[one] waits for event 'left'{AT}, but nobody can end that wait:\n"
        f"  one: waiting for event 'left'{AT}\n  two: waiting for event 'right'{AT}"
    ],
    "fails/never_closed": [
        f"[receives] waits for a value from channel 'numbers'{AT}, but nobody can end that wait:\n"
        f"  sends: returned\n  receives: waiting for a value from channel 'numbers'{AT}"
    ],
    "fails/channel_stays_full": [
        f"[sends] waits for room in channel 'numbers'{AT}, but nobody can end that wait:\n"
        f"  sends: waiting for room in channel 'numbers'{AT}\n  receives: returned"
    ],
    "fails/barrier_incomplete": [
        f"[eager] waits for barrier 'start'{AT}, but nobody can end that wait:\n"
        f"  eager: waiting for barrier 'start'{AT}\n  lazy: returned"
    ],
    # Rule 6: an expected crash.
    "fails/no_crash": ["[nothing] was expected to crash, but its function returned"],
    "fails/wrong_crash": [f"[aborts] {ABORTED} before its function returned"],
    "fails/other_kill": [f"[dies_alone] {KILLED} before its function returned"],
    "fails/crash_at_exit": ["[crashes_at_exit] called gentest::crash() after its function had returned"],
    "fails/check_then_crash": ["[fails_then_crashes] " + check("lhs=1, rhs=2")],
    # Rules 7 and 8: xfail() and skip().
    "fails/xfail_crash": [
        "[fails_then_crashes] " + check("lhs=1, rhs=2"),
        "[fails_then_crashes] called gentest::crash(), but the test doesn't expect that. Use expect_crash()",
    ],
    "fails/xfail_hang": ["team: not finished after 5000 ms:\n  hangs: running"],
    "fails/xfail_never_run": [misuse("this team was never run, so it tested nothing")],
    "fails/xfail_inside": ["[calls_xfail] " + misuse("xfail() belongs in the test, not in a function of its team")],
    "fails/record_inside": ["[records] " + misuse("recording belongs in the test, not in a function of its team")],
    "fails/skip_and_failure": ["[check_fails] " + check("with a message; lhs=2, rhs=3")],
    "fails/skip_and_late_check": ["[fails_late] " + check("lhs=1, rhs=2")],
    "fails/skip_and_late_exit": ["[exits_badly_late] exited with status 23 after its function had returned"],
    "fails/skip_and_unread": ["team: 1 value(s) in channel 'numbers' were never received"],
    "fails/skip_and_wait_and_unread": ["team: 1 value(s) in channel 'numbers' were never received"],
    "fails/sender_waits": ["team: 1 value(s) in channel 'numbers' were never received"],
    "fails/sender_skips": ["team: 1 value(s) in channel 'numbers' were never received"],
    # Rules 9 and 10: misuse.
    "fails/set_twice": ["[sets_twice] " + misuse("event 'once' is already set")],
    "fails/send_after_close": ["[sends_after_close] " + misuse("channel 'closed' is closed")],
    "fails/unread": ["team: 3 value(s) in channel 'numbers' were never received"],
    "fails/too_large": ["[sends_too_much] " + misuse("a value of 17825797 bytes can't be sent. The limit is 16 MiB")],
    "fails/unread_after_crash": ["team: 1 value(s) in channel 'numbers' were never received"],
    "fails/deep_value": ["[gives_chain] " + misuse("a value can nest up to 100 levels of structs and containers")],
    "fails/changed_value": [
        "[receives_keys] "
        + misuse("a value did not arrive as it was sent. Does its type depend on something that differs between processes?")
    ],
    "fails/other_thread": [
        "[waits_on_thread] "
        + misuse("an event, channel or barrier was used from another thread. Hand the value to the thread that runs the function")
    ],
    # A supervisor that ends or stops answering.
    "fails/supervisor_killed": ["team: its supervisor ended without a result"],
    "fails/supervisor_frozen": ["team: its supervisor did not answer within 10000 ms"],
}
LATE = "[late] this function isn't in the restarted program. A library that is loaded after main() starts can't add one"
if not WINDOWS:
    PASSES += ["fork/copies", "fork/copy_asserts", "fork/copy_expects"]
    FAILS |= {
        "fails/copy_returns": ["[copy_returns] exited with status 0 before its function returned"],
        "fails/late_function": [LATE],
        "fails/xfail_late_function": [LATE],
        "fails/connected": ["[fails_with_pipe] " + check("lhs=1, rhs=2", "ASSERT_EQ")],
        "fails/frozen_receiver": ["team: not finished after 5000 ms:\n  waits_for_text: running, last got event 'text'\n  sends_to_frozen: returned"],
        "fails/stream_in_use": ["[asserts_while_reading] " + check("lhs=1, rhs=2", "ASSERT_EQ")],
        "fails/crash_not_true": ["[exits_as_if_crashed] exited with status 4 before its function returned"],
        "fails/stopped_together": ["[asserts_when_connected] " + check("lhs=1, rhs=2", "ASSERT_EQ")],
        "fails/leftover_program": ["[leaves_a_program] exited with status 5 before its function returned"],
        "fails/broken_channel": [
            "[breaks_channel] sent something that gentest can't read. Does the function write to file descriptors that it didn't open?"
        ],
        "fails/closed_channel": [f"[closes_channel] {KILLED} before its function returned"],
    }
if sys.platform.startswith("linux"):
    FAILS |= {
        "fails/death_while_waiting": ["[dies] was killed by signal 15 (Terminated) before its function returned"],
        "fails/crash_while_waiting": [
            f"[waits_after_the_end] waits for event 'second'{AT}, but nobody can end that wait:\n"
            f"  dies: called gentest::crash()\n  waits_after_the_end: waiting for event 'second'{AT}"
        ],
    }
# What a program does before gentest::run_all_tests(), and what "faults" reports then.
HINT = "main() runs in every process of a team"
FAULTS = {
    "supervisor exits": [f"team: the restarted program exited with status 0 before gentest::run_all_tests() could answer. {HINT}"],
    "supervisor aborts": [f"team: the restarted program {ABORTED} before gentest::run_all_tests() could answer. {HINT}"],
    "supervisor is killed": [f"team: the restarted program {KILLED} before gentest::run_all_tests() could answer. {HINT}"],
    "supervisor sends garbage": ["team: its supervisor ended without a result"],
    "supervisor hangs": [f"team: the restarted program did not get to gentest::run_all_tests() within 10000 ms. {HINT}"],
    "member exits": ["exited with status 0 before its function started. Does main() call gentest::run_all_tests()?"],
    "member aborts": [f"{ABORTED} before its function started. Does main() call gentest::run_all_tests()?"],
    "member is killed": [f"{KILLED} before its function started. Does main() call gentest::run_all_tests()?"],
    "member hangs": ["team: not finished after 5000 ms:\n  nothing: starting"],
    "member sends garbage": ["sent something that gentest can't read. Does the function write to file descriptors that it didn't open?"],
}


@contextlib.contextmanager
def windows_process(process, access):
    kernel = ctypes.WinDLL("kernel32")
    kernel.OpenProcess.restype = ctypes.c_void_p
    handle = ctypes.c_void_p(kernel.OpenProcess(access, False, process))
    try:
        yield handle
    finally:
        if handle:
            kernel.CloseHandle(handle)


def running(process):
    """Whether a process still runs. One that ended but wasn't collected doesn't."""
    if WINDOWS:
        synchronize = 0x00100000
        with windows_process(process, synchronize) as handle:
            return bool(handle) and ctypes.WinDLL("kernel32").WaitForSingleObject(handle, 0) != 0
    if sys.platform.startswith("linux"):
        # Not every distribution has a ps that can look at one process.
        try:
            state = Path(f"/proc/{process}/stat").read_text(encoding="utf-8", errors="replace").rpartition(")")[2].split()[0]
        except (FileNotFoundError, ProcessLookupError):
            return False
        return state not in ("Z", "X")
    result = subprocess.run(["ps", "-o", "stat=", "-p", str(process)], capture_output=True, text=True, check=False)
    assert not result.stderr, result
    return bool(result.stdout.strip()) and not result.stdout.strip().startswith("Z")


def resume(process):
    if WINDOWS:
        suspend_resume = 0x0800
        with windows_process(process, suspend_resume) as handle:
            assert ctypes.WinDLL("ntdll").NtResumeProcess(handle) == 0
    else:
        os.kill(process, signal.SIGCONT)


def wait_until(condition, seconds, what):
    limit = time.monotonic() + seconds
    while not condition():
        assert time.monotonic() < limit, what
        time.sleep(0.02)


def processes_in(text):
    return {name: int(value) for name, value in re.findall(r"^(\w+)=(\d+)\r?$", text, re.MULTILINE)}


class Checks:
    def __init__(self, directory, binary, no_exceptions, library, late_library=""):
        os.environ |= {"TEAM_TEST_LIBRARY": library, "TEAM_TEST_LATE_LIBRARY": late_library}
        self.binary = os.path.abspath(binary)
        self.no_exceptions = os.path.abspath(no_exceptions)
        self.directory = directory

        # Copy this while there is no other thread. A process that one of them starts could inherit the file while it is
        # open for writing, and a system doesn't run such a file.
        self.replaceable = Path(directory, "replaced", Path(binary).name)
        self.replaceable.parent.mkdir()
        shutil.copy2(self.binary, self.replaceable)

    def run(self, name, binary=None, environment=None, kind="test", options=()):
        """Run one case. Returns its status, its output and the failures in its JUnit report."""
        with tempfile.TemporaryDirectory(dir=self.directory) as temporary:
            junit = Path(temporary, "report.xml")
            command = target_command(
                binary or self.binary, f"--run=team/{name}", f"--kind={kind}", "--no-color", f"--junit={junit}", *options
            )
            result = subprocess.run(
                command,
                capture_output=True,
                text=True,
                errors="replace",
                timeout=60,
                stdin=subprocess.DEVNULL,
                env=os.environ | (environment or {}),
                cwd=temporary,  # Some systems leave core dumps there.
            )
            reported = [failure.text for failure in ET.parse(junit).getroot().iter("failure")]
        output = result.stdout + result.stderr
        for process, value in processes_in(output).items():
            wait_until(lambda value=value: not running(value), 5, f"{name}: {process} still runs\n{output}")
        return result.returncode, output, reported

    def expect(self, name, issues, **options):
        status, output, reported = self.run(name, **options)

        def normalize(text):
            return re.sub(r"(tests/team/\w+\.hpp):\d+", r"\1:N", text.replace("\r\n", "\n").replace("\\", "/")).strip()

        assert status == (1 if issues else 0), (name, status, output)
        text = normalize(output)
        if issues:
            assert f"[ FAIL ] team/{name} :: {len(issues)} issue(s)" in text, output
            listed = text[text.index("issue(s)") :]
            assert "\n" + "\n".join(issues) + "\n" in listed, (issues, output)
            assert normalize("\n".join(reported)) == "\n".join(issues), (issues, reported)
            if name == "fails/frozen_receiver":
                assert "frozen" in processes_in(output), output
        else:
            assert f"[ PASS ] team/{name}" in text and not reported, output
        return output

    def outcomes(self):
        """skip() and xfail() keep their meaning."""
        for name in ("skip/alone", "skip/others_wait", "skip/others_finish", "skip/receiver", "skip/receiver_waits", "skip/worker_waits"):
            status, output, _ = self.run(name)
            assert status == 0 and re.search(rf"\[ SKIP \] team/{name} :: \[skips(_with)?\] not on this machine", output), output
        for name in ("xfail/check", "xfail/exception", *([] if WINDOWS else ["xfail/connected"])):
            status, output, _ = self.run(name)
            assert status == 0 and f"[ XFAIL ] team/{name} :: known" in output, output
        # A measured call ends at its first failure, but nothing may be missing from the report.
        for kind in ("bench", "jitter"):
            status, output, _ = self.run(f"measured/{kind}", kind=kind)
            assert status == 1 and "failed 1;" in output and "[fails_and_dies] EXPECT_EQ" in output, output
            assert f"[fails_and_dies] {KILLED} before its function returned" in output, output
        status, output, _ = self.run("measured/mistakes", kind="bench")
        assert status == 1 and "nothing was added to the team" in output and "the timeout must be positive" in output, output
        # What a process skipped doesn't explain this wait.
        status, output, _ = self.run("fails/skip_and_deadlock")
        assert status == 1 and "[waits_forever] waits for event 'never'" in output and "1 issue(s)" in output, output
        for _ in range(10):
            status, output, _ = self.run("fails/skip_and_two_waits")
            assert status == 1 and "[blamed] waits for event 'never'" in output and "1 issue(s)" in output, output

    def output(self):
        output = self.expect("fails/logs", FAILS["fails/logs"])
        assert output.count("printed by a function") == 1, output
        assert -1 < output.find("printed by the test") < output.find("printed by a function"), output
        assert output.count("[prints_and_logs] logged by a function") == 1, output

        for _ in range(10):
            output = self.expect("fails/output_before_assert", FAILS["fails/output_before_assert"])
            assert "held by printf" in output and "held by cout" in output, output

        # A sink of main() gets each message once, as the standard one does.
        output = self.expect("fails/logs", FAILS["fails/logs"], environment={"TEAM_TEST_SINK": "1"})
        assert output.count("[prints_and_logs] logged by a function") == 2 == output.count("logged by a function"), output

        # Nothing runs after a mistake in the test.
        for name in ("never_run", "mistakes", "nested"):
            assert "started=" not in self.expect(f"fails/{name}", FAILS[f"fails/{name}"]), name

        # The report points at the check, not at the test.
        _, output, _ = self.run("fails/check", options=["--github-annotations"])
        source = Path(__file__).parents[1].joinpath("team", "cases.hpp").read_text(encoding="utf-8").splitlines()
        line = next(number for number, text in enumerate(source, 1) if "void check_fails()" in text)
        assert re.search(rf"^::error file=\S*tests[/\\]team[/\\]cases\.hpp,line={line},", output, re.MULTILINE), output

    def library_at_exit(self):
        """A library of Windows can have a C runtime of its own. Its abort() has another status then."""
        own_runtime = WINDOWS and not re.search(rb"api-ms-win-crt-runtime|ucrtbase", Path(os.environ["TEAM_TEST_LIBRARY"]).read_bytes())
        end = "ended with status 0xC0000409 (fail fast)" if own_runtime else ABORTED
        self.expect("fails/library_at_exit", [f"[library_aborts_at_exit] {end} after its function had returned"])

    def limits(self):
        status, output, reported = self.run("fails/often")
        assert status == 1 and "1001 issue(s)" in output, output[:2000]
        assert "[fails_often] failed 1000 times, so the team was stopped" in "\n".join(reported), output[:2000]
        status, output, reported = self.run("fails/much_text")
        assert status == 1 and "1 issue(s)" in output, output[:2000]
        assert re.search(r"x{200000,}\.\.\. \(\d{6} more bytes\)", "\n".join(reported)), output[:2000]

    def fault(self, fault, issues):
        """Break one process before it does what it was started for."""
        marker = Path(self.directory, fault.replace(" ", "-"))
        status, output, reported = self.run("faults", environment={"TEAM_TEST_FAULT": fault, "TEAM_TEST_FAULT_MARKER": str(marker)})
        assert marker.exists() and status == 1 and "1 issue(s)" in output, (fault, output)
        assert len(reported) == 1 and issues[0] in reported[0].replace("\r\n", "\n"), (fault, reported, output)
        # No function runs until every process is ready.
        assert "started=" not in output, (fault, output)

    def stopped_together(self):
        """A process that sees the end of a stopped one isn't to blame. How far it gets is up to the system."""
        for _ in range(20):
            self.expect("fails/stopped_together", FAILS["fails/stopped_together"])

    def slow_death(self):
        """The system reports a death only after another process has failed because of it."""
        cause = "[dies_slowly] was killed by signal 15 (Terminated) before its function returned"
        consequence = "[reads_pipe] ASSERT_EQ"
        for name in ("fails/slow_death", "fails/xfail_slow_death"):
            # The system decides which message comes first. The cause must be there each time, in either order.
            consequence_first = 0
            for _ in range(20):
                status, output, _ = self.run(name)
                assert status == 1 and cause in output, output
                consequence_first += consequence in output
                if consequence_first == 3:
                    break
            assert consequence_first, f"{name}: the death was always known first, so nothing was tested"

    def core_dump(self):
        """A crash is reported even if another process fails before the system has dealt with it."""

        def crashed(name, processes, times):
            for _ in range(times):
                status, output, _ = self.run(name)
                for process in processes:
                    # How long the system takes for a core dump, and whether it saves one, is up to the machine.
                    crash = rf"\[{process}\] ({re.escape(ABORTED)} before its function returned|crashed, and was stopped while)"
                    assert status == 1 and re.search(crash, output), output

        crashed("fails/core_dump", ["aborts"], 5)
        crashed("fails/xfail_core_dump", ["aborts"], 5)
        crashed("fails/xfail_huge_core_dump", ["aborts"], 1)
        crashed("fails/xfail_pending_crashes", ["first", "second"], 3)

    def main_function(self):
        """What main() does in each process before the tests."""
        output = self.expect("fails/abort", FAILS["fails/abort"], environment={"TEAM_TEST_HANDLES_ABORT": "1"})
        assert output.count("handled=") == 1, output
        if WINDOWS:
            return

        status, output, _ = self.run("values", environment={"TEAM_TEST_CLOSES": "1"})
        expected = "main() must not close descriptors that it didn't open. If no team started this program, remove"
        assert status == 1 and expected in output and "exited with status 1 before gentest::run_all_tests() could answer" in output, output

        # A function is found by its name too, not only by its place.
        for name in ("fails/late_function", "fails/xfail_late_function"):
            assert "started=" not in self.expect(name, [LATE], environment={"TEAM_TEST_OTHER_FUNCTION": "1"})

    def signals(self):
        """A program that blocks or ignores the signal for the end of its processes."""
        started = time.monotonic()
        self.expect("several_teams", [])
        usual = time.monotonic() - started
        started = time.monotonic()
        self.expect("several_teams", [], environment={"TEAM_TEST_SIGCHLD": "blocked"})
        assert time.monotonic() - started < usual + 2.5, "nobody noticed the end of a process"

        self.expect("several_teams", [], environment={"TEAM_TEST_SIGCHLD": "ignored"})
        if sys.platform.startswith("linux"):
            for _ in range(10):
                status, output, _ = self.run("fails/supervisor_killed", environment={"TEAM_TEST_SIGCHLD": "ignored"})
                assert status == 1 and "member=" in output and "team: its supervisor ended without a result" in output, output
                # Nobody can be sure what became of the programs that its functions started.
                assert "team: some of its processes may still be running" in output, output

    def terminal(self):
        """At a terminal that stops what prints in the background."""
        import pty
        import termios

        program, terminal = pty.fork()
        if program == 0:
            settings = termios.tcgetattr(0)
            settings[3] |= termios.TOSTOP
            termios.tcsetattr(0, termios.TCSANOW, settings)
            os.environ["TEAM_TEST_PRINTS"] = "1"
            os.execv(self.binary, [self.binary, "--run=team/terminal", "--kind=test", "--no-color"])
        output = b""
        with contextlib.suppress(OSError):  # Linux reports the end like this.
            while part := os.read(terminal, 65536):
                output += part
        os.close(terminal)
        status = os.waitstatus_to_exitcode(os.waitpid(program, 0)[1])
        assert status == 0 and b"printed at the terminal" in output, (status, output.decode())
        assert output.count(b"printed by main()") == 3, output.decode()

    def without_exceptions(self):
        at = " at tests/team/no_exceptions.hpp:N"
        failures = [
            f"[checks_then_asserts] EXPECT_EQ    failed{at}: lhs=1, rhs=2",
            f"[checks_then_asserts] ASSERT_EQ    failed{at}: lhs=3, rhs=4",
        ]
        self.expect("no_exceptions/passes", [], binary=self.no_exceptions)
        self.expect("no_exceptions/asserts", failures, binary=self.no_exceptions)
        for name, function in (("skip", "skips"), ("skip_with_library", "skips_with_library")):
            status, output, _ = self.run(f"no_exceptions/{name}", binary=self.no_exceptions)
            assert status == 0 and f"[ SKIP ] team/no_exceptions/{name} :: [{function}] not here" in output, output

    def replaced(self):
        """The file was rebuilt while the tests ran: run the old program or none, but never the wrong function."""
        environment = {"TEAM_TEST_PROGRAM": str(self.replaceable), "TEAM_TEST_OTHER_PROGRAM": str(self.no_exceptions)}
        status, output, reported = self.run("runner/replaced", binary=self.replaceable, environment=environment)
        refused = "the program on disk is no longer the one that is running" in "\n".join(reported)
        assert (status == 0 and "started=" in output) or (status == 1 and refused and "started=" not in output), output
        assert not sys.platform.startswith("linux") or status == 0, output

    def runner_dies(self):
        """The supervisor stops everyone when the test run is killed."""
        cases = [("runner/killed", 2)] if WINDOWS else [("runner/killed", 2), ("runner/killed_with_program", 3)]
        for case, count in cases:
            with self.start(case, count) as (runner, processes):
                assert runner.wait(20) != 0
                for name, process in processes.items():
                    wait_until(lambda process=process: not running(process), 5, f"{name} still runs")

    def runner_freezes(self):
        """The supervisor keeps the deadline alone. Its result is there when the test run continues."""
        with self.start("runner/frozen", 2) as (runner, processes):
            started = time.monotonic()
            for name, process in processes.items():
                wait_until(lambda process=process: not running(process), 15, f"{name} still runs")
            assert running(runner.pid)
            # It has been stopped for longer than it would wait for the supervisor.
            time.sleep(max(0.0, started + 10.5 - time.monotonic()))
            resume(runner.pid)
            assert runner.wait(20) == 1
            output = Path(self.directory, "runner-frozen").read_text(encoding="utf-8").replace("\r\n", "\n")
            assert "team: not finished after 5000 ms:\n  does_to_runner: running" in output and "1 issue(s)" in output, output

    @contextlib.contextmanager
    def start(self, name, count):
        path = Path(self.directory, name.replace("/", "-"))
        with path.open("wb") as output:
            command = target_command(self.binary, f"--run=team/{name}", "--kind=test", "--no-color")
            runner = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=output, stderr=output)
        try:
            wait_until(lambda: len(processes_in(path.read_text(encoding="utf-8"))) == count, 20, f"{name} did not start")
            yield runner, processes_in(path.read_text(encoding="utf-8"))
        finally:
            runner.kill()
            runner.wait()

    def private_mode(self):
        """A leftover environment variable starts nothing and signals nobody."""

        def refused(value, expected, **options):
            result = subprocess.run(
                target_command(self.binary, "--run=team/values"), capture_output=True, text=True, timeout=60, env=os.environ | {MODE: value}, **options
            )
            assert result.returncode == 1 and expected in result.stderr and "PASS" not in result.stdout, (value, result)

        for value in ("", "other:token"):
            refused(value, f"{MODE} is private to gentest::Team")
        for value in ("supervisor", "member:token"):
            refused(value, f"If no team started this program, remove {MODE} from the environment")
        if WINDOWS:
            return

        # Something else happens to be on the descriptor.
        for sent in (b"", b"\x05\x00\x00\x00hello", b"\xff\xff\xff\xff"):
            ours, theirs = socket.socketpair()
            with ours, theirs:
                ours.sendall(sent)
                ours.shutdown(socket.SHUT_WR)
                descriptor = theirs.fileno()
                refused("member:token", "but not by its test", preexec_fn=lambda descriptor=descriptor: os.dup2(descriptor, 3), pass_fds=[3])


def main():
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        checks = Checks(directory, *sys.argv[1:])
        special = {"fails/library_at_exit", "fails/often", "fails/much_text", "fails/skip_and_deadlock"}
        special |= {"faults", "runner/replaced", "runner/killed", "runner/frozen"}
        special |= {"skip/alone", "skip/others_wait", "skip/others_finish", "xfail/check", "xfail/exception", "fails/skip_and_two_waits"}
        special |= {"measured/bench", "measured/jitter", "measured/mistakes", "skip/receiver", "skip/receiver_waits", "skip/worker_waits"}
        functions = [
            checks.runner_freezes,
            checks.outcomes,
            checks.output,
            checks.library_at_exit,
            checks.main_function,
            checks.limits,
            checks.without_exceptions,
            checks.replaced,
            checks.runner_dies,
            checks.private_mode,
        ]
        if not WINDOWS:
            special |= {"runner/killed_with_program", "terminal", "xfail/connected"}
            functions += [checks.stopped_together, checks.signals, checks.terminal]
        if sys.platform.startswith("linux"):
            special |= {"fails/slow_death", "fails/xfail_slow_death", "fails/core_dump", "fails/xfail_core_dump"}
            special |= {"fails/xfail_huge_core_dump", "fails/xfail_pending_crashes"}
            functions += [checks.slow_death, checks.core_dump]

        # A new case needs an expectation.
        listed = subprocess.run(target_command(checks.binary, "--list"), capture_output=True, text=True, check=True, timeout=60).stdout
        names = set(re.findall(r"^\s*team/([\w/]+)", listed, re.MULTILINE))
        assert names == {*PASSES, *FAILS, *special}, names ^ {*PASSES, *FAILS, *special}

        # Most of the longest ones only wait, so they start first and leave room for others.
        with ThreadPoolExecutor(max_workers=8) as pool:
            work = {function.__name__: pool.submit(function) for function in functions}
            work |= {fault: pool.submit(checks.fault, fault, issues) for fault, issues in FAULTS.items()}
            work |= {name: pool.submit(checks.expect, name, issues) for name, issues in FAILS.items()}
            work |= {name: pool.submit(checks.expect, name, []) for name in PASSES}
        failed = {name: future.exception() for name, future in work.items() if future.exception()}
        for name, error in failed.items():
            print(f"FAILED {name}: {type(error).__name__}: {error}\n")
        assert not failed, f"{len(failed)} of {len(work)} checks failed: {', '.join(failed)}"
        print(f"{len(work)} checks passed")


if __name__ == "__main__":
    main()
