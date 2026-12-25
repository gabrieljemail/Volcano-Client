"""Things a vanilla client never does, looked for in one scenario's packets."""
import math
import statistics

MOVEMENT = ("pos", "pos_rot", "rot", "status")


def by_tick(packets):
    ticks = {}
    for packet in packets:
        if packet["from"] == "client":
            ticks.setdefault(packet["tick"], []).append(packet)
    return [ticks[index] for index in sorted(ticks)]


def pacing(packets, _):
    times = [p["time"] for p in packets if p["name"] == "tick_end"]
    gaps = [(b - a) * 1000 for a, b in zip(times, times[1:])]
    if not gaps:
        return ["no ticks"]
    mean = statistics.mean(gaps)
    if abs(mean - 50) > 1:
        return [f"ticks average {mean:.1f} ms, not 50"]
    return []


def one_movement_per_tick(packets, _):
    bad = 0
    for tick in by_tick(packets):
        # A teleport answer carries its own movement packet.
        answers = sum(p["name"] == "accept_teleport" for p in tick)
        bad += sum(p["name"] in MOVEMENT for p in tick) - answers > 1
    return [f"{bad} ticks sent several movement packets"] if bad else []


def input_before_movement(packets, _):
    bad = 0
    for tick in by_tick(packets):
        names = [p["name"] for p in tick]
        moves = [i for i, name in enumerate(names) if name in MOVEMENT]
        inputs = [i for i, name in enumerate(names)
                  if name in ("player_input", "player_command")]
        bad += bool(moves and inputs and max(inputs) > min(moves))
    return [f"{bad} ticks sent input after movement"] if bad else []


def steady_speed(packets, scenario):
    """While a direction is held on flat ground every tick covers the same
    distance, once it has had time to get up to speed."""
    steps = []
    previous = None
    held = 0
    for tick in by_tick(packets):
        for packet in tick:
            if packet["name"] == "player_input":
                if not packet["forward"]:
                    held = 0
                elif not held:
                    held = 1
        moves = [p for p in tick if p["name"] in ("pos", "pos_rot")]
        position = (moves[-1]["x"], moves[-1]["z"]) if moves else None
        if held > scenario.get("settle", 20):
            steps.append(math.dist(position, previous)
                         if position and previous else 0.0)
        held += bool(held)
        previous = position or previous
    if len(steps) < 20:
        return [f"only {len(steps)} steady ticks to measure"]
    median = statistics.median(steps)
    bad = [s for s in steps if abs(s - median) > 0.005]
    if not bad:
        return []
    return [f"{len(bad)} of {len(steps)} steady ticks did not move "
            f"{median:.4f} blocks (seen {min(bad):.4f} to {max(bad):.4f})"]


def jump_delay(packets, scenario):
    """With jump held, vanilla waits 10 ticks between jumps."""
    floor = scenario["floor"]
    takeoffs = []
    grounded = True
    for index, tick in enumerate(by_tick(packets)):
        for packet in tick:
            if "y" not in packet:
                continue
            if grounded and packet["y"] > floor + 0.01:
                takeoffs.append(index)
            grounded = packet["y"] <= floor + 0.01
    gaps = [b - a for a, b in zip(takeoffs, takeoffs[1:])]
    if not gaps:
        return ["fewer than two jumps"]
    if min(gaps) < 10:
        return [f"{len(takeoffs)} jumps, as close as {min(gaps)} ticks apart"]
    return []


ALWAYS = [pacing, one_movement_per_tick, input_before_movement]
NAMED = {"steady_speed": steady_speed, "jump_delay": jump_delay}


def run(packets, scenario):
    results = {}
    for check in ALWAYS + [NAMED[name] for name in scenario.get("checks", [])]:
        results[check.__name__] = check(packets, scenario)
    return results
