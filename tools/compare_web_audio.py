#!/usr/bin/env python3
"""Compare web-audio-offline.html --dump-dom and YONDER_WEB_AUDIO_SAMPLES=1 output."""
import argparse
import json
import math
from pathlib import Path


def capture(path):
    text = path.read_text()
    if '<pre id="samples"' in text:
        text = text.split('<pre id="samples"', 1)[1].split('>', 1)[1].split('</pre>', 1)[0]
    else:
        text = next((row for row in text.splitlines() if row.startswith('{"ramp":')), '')
    if not text:
        raise ValueError(f'No completed render in {path}')
    return json.loads(text)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidate', type=Path)
    args = parser.parse_args()
    reference = capture(args.reference)
    candidate = capture(args.candidate)
    if not reference or reference.keys() != candidate.keys():
        raise ValueError('Different graph sets')
    print('graph          frames      maximum          RMS   meter (dB)')
    for key, expected in reference.items():
        actual = candidate[key]
        left, right = expected['samples'], actual['samples']
        if not left or len(left) != len(right):
            raise ValueError(f'{key} frame count mismatch')
        errors = [abs(a - b) for a, b in zip(left, right)]
        rms = math.sqrt(math.fsum(d*d for d in errors) / len(left))
        meter = abs(expected['reduction'] - actual['reduction'])
        if not math.isfinite(rms + meter):
            raise ValueError(f'{key} nonfinite output')
        print(f'{key:14} {len(left):6} {max(errors):12.5g} {rms:12.5g} {meter:12.5g}')


if __name__ == '__main__':
    main()
