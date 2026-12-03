#!/usr/bin/env python3
"""Independent continuous-trajectory reference for native-time contact history.

DCF90 leaves one slot empty. DCDC0 starts at the next-write cursor and scans
backwards toward the tail, including its authored stale-head value. Preserve
that exact selection rather than replacing it with a generic rolling maximum.
"""
import math

GROUND = 1.3
THRESHOLD = 1.2000000476837158

def simulate(rate, amplitude, duration, phase, present_start):
    values = [0.0] * 60
    head = tail = 0
    previous = GROUND
    start_time = -phase / 120 / 127
    for frame in range(math.ceil((duration - start_time) * rate) + 4):
        time = start_time + frame / rate
        y = GROUND if time < 0 else GROUND + amplitude * math.sin(math.pi * time / duration)
        counter = present_start + frame
        accepted = rate == 60 or (counter % 3 != 0 if rate == 90 else counter % 2 == 0)
        if accepted:
            values[head] = y
            head = (head + 1) % 60
            if head == tail:
                tail = (tail + 1) % 60
        if previous > GROUND and y < GROUND:
            cursor = head
            maximum = 0.0
            for _ in range(60):
                if cursor == tail:
                    break
                maximum = max(maximum, values[cursor])
                cursor = (cursor - 1) % 60
            depth = maximum - GROUND + 1
            active = depth > THRESHOLD
            return (depth, int(64 * (1 + .125 * depth)) if active else 0,
                    .025 + .003125 * depth if active else 0, time, active)
        previous = y
    raise AssertionError((rate, amplitude, duration, phase, present_start))

results = {rate: dict(cases=0, max_depth_error=0.0, max_count_error=0,
                     max_vertical_error=0.0, max_cross_time_error=0.0,
                     enable_disagreements=0) for rate in (90, 120)}
for amplitude in (.25, .5, 1.0, 2.0):
    for duration in (.371, .517, .743, 1.107, 1.631, 2.831):
        for phase in range(128):
            native = simulate(60, amplitude, duration, phase, 0)
            for rate in (90, 120):
                for present_start in range(6):
                    target = simulate(rate, amplitude, duration, phase, present_start)
                    result = results[rate]
                    result['cases'] += 1
                    for key, index in [('max_depth_error', 0), ('max_count_error', 1),
                                       ('max_vertical_error', 2), ('max_cross_time_error', 3)]:
                        result[key] = max(result[key], abs(native[index] - target[index]))
                    result['enable_disagreements'] += native[4] != target[4]
for rate, result in results.items():
    assert result['cases'] == 18432
    assert not result['enable_disagreements']
    assert result['max_depth_error'] < .018
    assert result['max_count_error'] <= 1
    assert result['max_vertical_error'] < .0000562
    assert result['max_cross_time_error'] <= 1 / rate + 1e-12
print("Particle native-history phase reference: 18,432 arcs per rate, count error<=1, vertical error<0.0000562, crossing<=one target vblank")

# The authored d>1.2 condition itself is a discontinuous sample threshold.
# Retain/report phase-sensitive enabling instead of calling every emission exact.
boundary = {90: 0, 120: 0}
for amplitude in (.199, .20001, .2001, .201, .205):
    for duration in (.371, .517, .743, 1.107):
        for phase in range(128):
            native = simulate(60, amplitude, duration, phase, 0)
            for rate in (90, 120):
                for present_start in range(6):
                    target = simulate(rate, amplitude, duration, phase, present_start)
                    if native[4] != target[4]:
                        boundary[rate] += 1
                        assert max(abs(native[0] - 1.2), abs(target[0] - 1.2)) < .018
print("Authored near-threshold phase-sensitive enable cases retained:", boundary)
