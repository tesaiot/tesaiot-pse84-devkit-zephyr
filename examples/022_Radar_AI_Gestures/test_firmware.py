#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify radar inference from a saved UART transcript with command markers."""

import argparse
import math
from pathlib import Path
import struct
import sys
import zlib

LABELS = ['unlabelled', 'Circle', 'Push']

def fields(line):
    return dict(item.split('=', 1) for item in line.split() if '=' in item)

def check(condition, message):
    if not condition:
        raise AssertionError(message)

def crc(raw):
    return f'{zlib.crc32(struct.pack("<" + "H" * len(raw), *raw)):08x}'


class Transcript:
    def __init__(self, capture):
        self.remaining = iter(line.strip() for line in capture.splitlines() if line.strip())
        self.lines = []
        self.sequence = 0

    def send(self, command):
        observed = next(self.remaining, None)
        check(observed == "> " + command, f"Expected command {command!r}, got {observed!r}")

    def wait(self, predicate):
        for line in self.remaining:
            check(not line.startswith("> "), f"Missing response before {line}")
            check("FATAL" not in line and "ASSERTION FAIL" not in line, line)
            self.lines.append(line)
            if predicate(line):
                return line
        raise ValueError("Transcript ended before the required response")

    def ask(self, command, terminal, *, success=True):
        self.sequence += 1
        token = f"t{self.sequence}"
        start = len(self.lines)
        self.send(f"ai {command} {token}")
        line = self.wait(lambda s: fields(s).get("token") == token
                         and s.startswith(("FAIL ", terminal)))
        check(line.startswith("OK " if success else "FAIL "), line)
        return fields(line), [s for s in self.lines[start:] if fields(s).get("token") == token]

def verify_score(line):
    f = fields(line)
    scores = [struct.unpack('<f', struct.pack('<I', int(x, 16)))[0] for x in f['bits'].split(',')]
    check(len(scores) == 3 and all(math.isfinite(x) and 0 <= x <= 1 for x in scores), line)
    check(abs(sum(scores) - 1) < 0.001, line)
    check(LABELS[max(range(3), key=scores.__getitem__)] == f['class'], line)
    check(all(abs(int(f[f'p{i}']) - scores[i] * 1_000_000) <= 2 for i in range(3)), line)
    return scores

def info(board):
    data, _ = board.ask('info', 'OK AI INFO')
    check(data['chapter'] == '022' and data['classes'].split(',') == LABELS, data)
    check(data['model'] == '850a926a-3fd3-4acd-9280-478d7a438955', data)
    check(data['adc_bits'] == '12' and data['frames_per_window'] == '10', data)
    check(0 < int(data['arena']) <= 16384 and data['active'] == '0', data)

def selftest(board):
    data, lines = board.ask('selftest', 'OK AI SELFTEST')
    rows = [s for s in lines if s.startswith('DATA AI SELF ')]
    check(len(rows) == 6 and data['repeat_exact'] == '1', lines)
    check(data['warmup_checked'] == '1' and data['guards_checked'] == '1', data)
    for p in range(2):
        for w in range(3):
            line = rows[p * 3 + w]
            f = fields(line)
            check(int(f['pass']) == p and int(f['window']) == w, line)
            verify_score(line)
            raw = [1024 + ((frame * 37 + i * 53 + (i * i) % 97) % 2048)
                   for frame in range(w * 10, w * 10 + 10) for i in range(128)]
            check(crc(raw) == f['crc'], line)
            check(f['bits'] == fields(rows[w])['bits'], 'Reset not reproducible')

def live(board, windows):
    snapshots = []
    for _ in range(2):
        done, lines = board.ask('run 1', 'OK AI DONE')
        rows = [s for s in lines if s.startswith('DATA AI RESULT ')]
        check(done['windows'] == '1' and done['frames'] == '10' and done['rf'] == 'off', done)
        check(len(rows) == 1, lines)
        verify_score(rows[0])
        f = fields(rows[0])
        check(35_000 <= int(f['capture_us']) <= 150_000 and int(f['infer_us']) > 0, f)
        dump, raw_lines = board.ask('dump', 'OK AI DUMP')
        raw = []
        for line in raw_lines:
            if not line.startswith('DATA AI RAW '):
                continue
            item = fields(line)
            check(int(item['frame']) == len(raw) // 128, line)
            check(len(item['raw']) == 384, line)
            raw += [int(item['raw'][i:i+3], 16) for i in range(0, 384, 3)]
        check(len(raw) == 1280 and min(raw) < max(raw) <= 4095, 'Bad raw ADC capture')
        check(crc(raw) == dump['crc'] == f['crc'], 'Raw CRC mismatch')
        snapshots.append(raw)
    check(snapshots[0] != snapshots[1], 'ADC capture was repeated or stale')
    done, lines = board.ask(f'run {windows}', 'OK AI DONE')
    rows = [s for s in lines if s.startswith('DATA AI RESULT ')]
    check(int(done['windows']) == windows and len(rows) == windows, done)
    for index, row in enumerate(rows):
        check(int(fields(row)['window']) == index, 'Dropped or reordered prediction')
        verify_score(row)
    check(int(done['elapsed_ms']) > 0 and int(done['frames']) == windows * 10
          and done['rf'] == 'off', done)
    if windows >= 100:
        predictions_per_second = windows * 1000 / int(done['elapsed_ms'])
        check(18 <= predictions_per_second <= 21, 'Unexpected continuous prediction rate')

def control(board):
    start, _ = board.ask('start', 'OK AI START')
    token = start['token']
    board.wait(lambda s: s.startswith('DATA AI RESULT ') and fields(s).get('token') == token)
    busy, _ = board.ask('reset', 'OK AI RESET', success=False)
    check(busy.get('token') is not None and board.lines[-1].startswith('FAIL AI BUSY'), 'Reset allowed while active')
    _, _ = board.ask('run 1', 'OK AI START', success=False)
    check(board.lines[-1].startswith('FAIL AI BUSY'), 'Second run accepted while active')
    board.ask('stop', 'OK AI STOP')
    done = fields(board.wait(lambda s: s.startswith('OK AI DONE ') and fields(s).get('token') == token))
    check(done['stopped'] == '1' and int(done['windows']) < 1200 and done['rf'] == 'off', done)
    status, _ = board.ask('status', 'OK AI INFO')
    check(status['active'] == '0', status)

def check_parser(board):
    cases = [('run ' + n, 'ARGUMENT') for n in ['0', '-1', '+1', '1201', 'abc', '1junk', '9999999999999999999']]
    cases += [('unknown', 'COMMAND'), ('info extra', 'COMMAND')]
    for command, error in cases:
        board.ask(command, 'OK AI IMPOSSIBLE', success=False)
        check(board.lines[-1].startswith(f'FAIL AI {error} '), board.lines[-1])
    board.send('x' * 300)
    board.wait(lambda s: s == 'FAIL AI COMMAND_TOO_LONG')
    info(board)

def reset(board):
    board.ask('reset', 'OK AI RESET')
    board.ask('dump', 'OK AI DUMP', success=False)
    check(board.lines[-1].startswith('FAIL AI NO_CAPTURE'), 'Stale capture survived reset')
    data, _ = board.ask('run 1', 'OK AI DONE')
    check(data['windows'] == '1', data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved radar-ai.log")
    parser.add_argument("--windows", type=int, default=100, choices=range(1, 1201),
                        metavar="1..1200", help="Window count used by the live capture")
    args = parser.parse_args()
    try:
        board = Transcript(args.log.read_text(encoding="utf-8", errors="replace"))
        board.ask("stop", "OK AI STOP")
        for _ in range(30):
            state, _ = board.ask("status", "OK AI INFO")
            if state["active"] == "0":
                break
        else:
            raise ValueError("Radar did not return to idle")
        info(board)
        selftest(board)
        live(board, args.windows)
        control(board)
        check_parser(board)
        reset(board)
        board.send("ai stop cleanup")
        check(next(board.remaining, None) is None, "Unexpected trailing transcript data")
    except OSError as error:
        print(f"Unable to read {args.log}: {error}", file=sys.stderr)
        return 2
    except (AssertionError, ValueError, KeyError, ZeroDivisionError, struct.error) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("PASS: model identity, deterministic inference, live ADC CRC and scores, control, parser, and reset")
    return 0


if __name__ == "__main__":
    sys.exit(main())
