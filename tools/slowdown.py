"""Summarize H700 player GPU reports locally. Print only aggregate numbers."""

from dataclasses import dataclass
from pathlib import Path
import re
import sys
from typing import BinaryIO

# Accept only the complete GPU summary. Never forward the contents of a log.
REPORT = re.compile(
    rb"H2GPU frame=(\d{1,10}) fps=(\d{1,6}\.\d{2}) mats=\d+ "
    rb"bad=(\d+) errors=(\d+) sw=(\d+) draws=\d+ tris=\d+ lists=\d+ "
    rb"clears=\d+ reads=\d+ loads=\d+ hits=\d+ MB=\d+ ms/f "
    rb"cross=\d+\.\d+ compile=\d+\.\d+ tex=\d+\.\d+ pack=\d+\.\d+ "
    rb"gl=(\d{1,10}\.\d+) read=\d+\.\d+"
)


@dataclass(frozen=True)
class Run:
    first: int
    last: int
    count: int
    low: float
    max_gl_ms: float


@dataclass
class Summary:
    reports: int = 0
    invalid: int = 0
    resets: int = 0
    flagged: int = 0
    longest: Run | None = None


def analyze(source: BinaryIO) -> Summary:
    result = Summary()
    previous = 0
    ready = False
    streak = None
    while line := source.readline(4096):
        # Drain long lines in bounded chunks even if a log ends in damaged data.
        long_line = len(line) == 4096 and not line.endswith(b"\n")
        if long_line:
            while (rest := source.readline(4096)) and not rest.endswith(b"\n"):
                pass
        if not line.startswith(b"H2GPU "):
            continue
        match = None if long_line else REPORT.fullmatch(line.rstrip(b"\r\n"))
        if not match:
            result.invalid += 1
            streak = None
            ready = False
            continue
        frame, fps, bad, errors, software, gl = match.groups()
        number, rate, gl_ms = int(frame), float(fps), float(gl)
        if result.reports and number <= previous:
            ready = False
            streak = None
            result.resets += 1
        previous = number
        result.reports += 1
        if any(value.strip(b"0") for value in (bad, errors, software)):
            result.flagged += 1
        if rate >= 15:
            ready = True
        if not ready or rate >= 5:
            streak = None
            continue
        if streak is None:
            streak = Run(number, number, 1, rate, gl_ms)
        else:
            streak = Run(streak.first, number, streak.count + 1,
                         min(rate, streak.low), max(gl_ms, streak.max_gl_ms))
        if streak.count >= 3 and (not result.longest or streak.count > result.longest.count):
            result.longest = streak
    return result


def main(args: list[str]) -> int:
    if len(args) != 1:
        print("Usage: python3 tools/slowdown.py log.txt", file=sys.stderr)
        return 2
    try:
        with Path(args[0]).open("rb") as log:
            summary = analyze(log)
    except (OSError, ValueError):
        print("Could not read the local log.", file=sys.stderr)
        return 2
    if not summary.reports:
        print("No complete H700 GPU reports found.", file=sys.stderr)
        return 1
    print(f"GPU reports {summary.reports}, malformed {summary.invalid}, "
          f"counter resets {summary.resets}, reports with bad/errors/sw flags {summary.flagged}")
    run = summary.longest
    if run:
        print(f"Longest slowdown by report count, frames {run.first} to {run.last}")
        print(f"{run.count} consecutive reports below 5 fps, lowest {run.low:.2f} fps, "
              f"highest reported GL time {run.max_gl_ms:.1f} ms/frame")
    else:
        print("No qualifying slowdown found in the recorded reports.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
