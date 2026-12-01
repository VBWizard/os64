#!/usr/bin/env python3
"""The ceilings tools/mutants_parallel.py puts on what it runs: a mutant that
prints without end is stopped at the file ceiling, one that allocates without
end at the memory ceiling, one that leaves a process behind has it ended
with its harness call (while a process of the same name outside the run is
left alone), and a mutant beside them is judged as usual. And a run stopped
by a signal to the runner ends the harness call it is in the middle of,
writes that mutant down as interrupted and exits 130.

    python3 tools/test_mutants_parallel_caps.py

The runner itself is run, with small ceilings, on a tree this test makes with
mkdtemp and removes at the end: a harness of a mutant of each kind and the
one suite it names. Whether there is a memory ceiling is the runner's to say, in its
first lines, and the test believes that and nothing of its own: where there
is none, the mutant that allocates has nothing to be stopped by but the
address-space limit it gives itself, which is there so that this test cannot
be what takes a machine down, and the case is said to be skipped.
"""
import os
import pathlib
import shutil
import signal
import subprocess
import sys
import tempfile
import time

RUNNER = pathlib.Path(__file__).resolve().parent / 'mutants_parallel.py'
FILE_MIB = 2
MEMORY_GIB = 1

HARNESS = r'''#!/usr/bin/env python3
import argparse, pathlib, subprocess, sys
parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path)
parser.add_argument('--only')
args = parser.parse_args()
SUITE = 'tools/fake_suite.sh'
# What each mutant makes the suite do.
mutants = [
    ('prints-without-end', 'yes a line of failure output'),
    # Under a limit of its own, four times the test's ceiling, and saying so
    # when it has passed twice the ceiling: a run with a memory ceiling ends
    # it before it can.
    ('allocates-without-end', "ulimit -v 4194304; python3 -c '\nx = []\nfor i in range(1 << 20):\n"
     "    x.append(bytes([1]) * (64 << 20))\n    if i == 32: print(\"PAST THE CEILING\", flush=True)\n'"),
    ('fails-quietly', 'false'),
    # Leaves a spinner behind it, its pid where the test says, and fails.
    ('leaves-a-child', "(exec -a caps-leftover bash -c 'while :; do :; done') &\n"
     'echo $! > "$CAPS_LEFTOVER"; exit 1'),
    # Spins until something ends it, its pid where the test says: the run is
    # stopped in the middle of it.
    ('spins-until-stopped', "(exec -a caps-leftover bash -c 'while :; do :; done') &\n"
     'echo $! > "$CAPS_LEFTOVER"; wait'),
    ('passes', 'true'),
]
for name, command in mutants:
    if args.only and args.only not in name:
        continue
    log = args.logs / f'{name}.log'
    with log.open('w') as out:
        code = subprocess.run(['bash', SUITE, command], stdout=out, stderr=out, timeout=120).returncode
    body = log.read_text(errors='replace')
    print(f'{name}: {"caught" if code != 0 else "MISSED"}', flush=True)
'''
SUITE = '#!/bin/bash\n# With no argument, the unmutated suite: it passes.\n[ $# -eq 0 ] && exit 0\neval "$1"\n'


def leftover(pid):
    """Whether `pid` is still the mutant's spinner, running: its own name,
    and not a zombie waiting for whoever inherited it."""
    try:
        stat = pathlib.Path(f'/proc/{pid}/stat').read_text()
        cmdline = pathlib.Path(f'/proc/{pid}/cmdline').read_bytes()
    except OSError:
        return False
    return cmdline.startswith(b'caps-leftover\0') and stat.rpartition(')')[2].split()[0] != 'Z'


def main():
    base = pathlib.Path(tempfile.mkdtemp(prefix='caps-test.'))
    failed = 0

    def check(ok, what):
        nonlocal failed
        print(('ok   ' if ok else 'FAIL ') + what)
        failed += not ok

    # A spinner by the same name as the one a mutant leaves, which is no
    # process of the run's: the run must not end it.
    beside = subprocess.Popen(['caps-leftover', '-c', 'while :; do :; done'], executable='/bin/bash')
    pidfile = base / 'leftover.pid'
    left = spun = runner = None
    try:
        tree, out = base / 'tree', base / 'out'
        for d in ('userland', 'tools', 'abi', 'shared'):
            (tree / d).mkdir(parents=True)
        (tree / 'tools' / 'fake_mutants.py').write_text(HARNESS)
        (tree / 'tools' / 'fake_suite.sh').write_text(SUITE)
        names = ['prints-without-end', 'allocates-without-end', 'fails-quietly', 'leaves-a-child', 'passes']
        run = subprocess.run([sys.executable, str(RUNNER), 'fake_mutants.py:2', '--src', str(tree), '--out', str(out),
                              '--file-mib', str(FILE_MIB), '--memory-gib', str(MEMORY_GIB), '--only', ','.join(names)],
                             capture_output=True, text=True, timeout=600, env=dict(os.environ, CAPS_LEFTOVER=str(pidfile)))
        said = run.stdout
        left = int(pidfile.read_text()) if pidfile.is_file() else None
        check(left is not None and 'fake_mutants leaves-a-child:' not in said,
              'the mutant that leaves a spinner behind ran, and is caught')
        check(left is not None and not leftover(left), 'and its spinner is gone when its harness call is over')
        check(beside.poll() is None, 'while a process of the same name outside the run is untouched')
        check(f'no file past {FILE_MIB} MiB' in said, 'the run says its file ceiling')
        scope = f'no worker past {MEMORY_GIB} GiB of memory' in said
        check(scope != ('NO MEMORY CEILING' in said), 'the run says whether it has a memory ceiling')
        logs = list(out.glob('logs/*/prints-without-end.log'))
        check(len(logs) == 1 and 0 < logs[0].stat().st_size <= FILE_MIB << 20,
              'the mutant that prints without end wrote a log, and no more than the ceiling')
        check('fake_mutants prints-without-end: MISSED' not in said and 'prints-without-end: no verdict' not in said,
              'and is counted as caught')
        check('fake_mutants fails-quietly:' not in said, 'a mutant that fails is caught beside it')
        check('fake_mutants passes: MISSED' in said, 'a mutant that passes is missed, as ever')
        check('fake_mutants allocates-without-end: MISSED' not in said,
              'the mutant that allocates without end was ended, not passed')
        if scope:
            grew = list(out.glob('logs/*/allocates-without-end.log'))
            check(len(grew) == 1 and 'PAST THE CEILING' not in grew[0].read_text(errors='replace'),
                  'and by the memory ceiling, before it held twice that')
            check('\ncaught ' in said and ' of 5\n' in said, 'and the run reached its summary after it')
        else:
            print('skip the memory ceiling: the runner says it has none here')
        biggest = max((f.stat().st_size for f in out.rglob('*') if f.is_file()), default=0)
        check(biggest <= FILE_MIB << 20, 'nothing the run left is larger than the ceiling')

        # A run stopped by a signal to the runner, in the middle of a mutant
        # whose harness call would otherwise spin for as long as its case
        # timeout. Each wait has its own bound, so a broken run fails the
        # case and cannot hang the test.
        stopfile, stopped = base / 'stopped.pid', base / 'stopped.out'
        with stopped.open('w') as said_to:
            runner = subprocess.Popen([sys.executable, str(RUNNER), 'fake_mutants.py:1', '--src', str(tree),
                                       '--out', str(base / 'out-stopped'), '--file-mib', str(FILE_MIB),
                                       '--memory-gib', str(MEMORY_GIB), '--only', 'spins-until-stopped'],
                                      stdout=said_to, stderr=subprocess.STDOUT,
                                      env=dict(os.environ, CAPS_LEFTOVER=str(stopfile)))
        until = time.monotonic() + 120
        while not (stopfile.is_file() and stopfile.read_text().strip()) and time.monotonic() < until \
                and runner.poll() is None:
            time.sleep(0.1)
        spun = int(stopfile.read_text()) if stopfile.is_file() and stopfile.read_text().strip() else None
        check(spun is not None and leftover(spun), 'a stopped run: its mutant was spinning when the signal came')
        runner.send_signal(signal.SIGTERM)
        sent = time.monotonic()
        try:
            code = runner.wait(timeout=10)
        except subprocess.TimeoutExpired:
            code = None
        gone = spun is not None and not leftover(spun)
        check(gone, 'and its spinner is gone when the runner is stopped')
        check(code == 130, f'and the runner exited 130 within ten seconds (exit {code}, '
                           f'{time.monotonic() - sent:.1f} s)')
        told = stopped.read_text(errors='replace')
        check('STOPPED by a signal' in told and 'spins-until-stopped: interrupted' in told
              and 'spins-until-stopped: caught' not in told,
              'and the runner said it was stopped, with the mutant interrupted and not caught')
        check(beside.poll() is None, 'while a process of the same name outside the run is untouched')
    finally:
        # Each process stopped by its own pid: a runner a broken stop left
        # running, the spinner beside the runs, and either mutant's should a
        # run have left it.
        if runner is not None and runner.poll() is None:
            runner.kill()
            runner.wait()
        beside.kill()
        beside.wait()
        for pid in (left, spun):
            if pid is not None and leftover(pid):
                os.kill(pid, signal.SIGKILL)
        shutil.rmtree(base)
    print(f'mutants_parallel caps: {"all cases held" if not failed else f"{failed} cases FAILED"}')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
