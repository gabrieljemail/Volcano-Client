#!/usr/bin/env python3
"""Puts the headless client through Sonar's anti-bot verification (gravity,
collision and boat checks) on a local Velocity proxy in front of a vanilla
server. Passing is printed as ok; the reason for a failure is Sonar's own.

Takes the jars run.py takes, plus Velocity and the Sonar Velocity plugin.
Sonar downloads its libraries the first time."""
import argparse
import pathlib
import re
import shutil
import subprocess
import sys
import time

import capture
from run import PORT, Client, Server

VELOCITY_PORT = 25598
VELOCITY_TOML = f"""config-version = "2.7"
bind = "127.0.0.1:{VELOCITY_PORT}"
online-mode = false
force-key-authentication = false
player-info-forwarding-mode = "NONE"

[servers]
lobby = "127.0.0.1:{PORT}"
try = ["lobby"]

[forced-hosts]
"""


def start_velocity(java, velocity, sonar, folder):
    (folder / "plugins").mkdir(parents=True, exist_ok=True)
    (folder / "velocity.toml").write_text(VELOCITY_TOML)
    shutil.copy(sonar, folder / "plugins" / "sonar.jar")
    log_path = folder / "harness-velocity.log"
    with open(log_path, "w") as log:
        process = subprocess.Popen(
            [java, "-jar", str(velocity.resolve())], cwd=folder,
            stdin=subprocess.PIPE, stdout=log, stderr=log, text=True)
    deadline = time.monotonic() + 120
    while "Done (" not in log_path.read_text(errors="replace"):
        if process.poll() is not None or time.monotonic() > deadline:
            sys.exit(f"velocity didn't start, see {log_path}")
        time.sleep(0.5)
    return process, log_path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--client", type=pathlib.Path, required=True)
    parser.add_argument("--server-jar", type=pathlib.Path, required=True)
    parser.add_argument("--velocity-jar", type=pathlib.Path, required=True)
    parser.add_argument("--sonar-jar", type=pathlib.Path, required=True)
    parser.add_argument("--java", default="java")
    parser.add_argument("--work", type=pathlib.Path,
                        default=pathlib.Path("harness-out"))
    parser.add_argument("--accept-eula", action="store_true", required=True)
    args = parser.parse_args()

    out = args.work.resolve()
    server = Server(args.java, args.server_jar, out / "server")
    velocity = client = None
    try:
        velocity, log = start_velocity(args.java, args.velocity_jar,
                                       args.sonar_jar, out / "velocity")
        recorder = capture.Recorder()
        proxy = capture.start_proxy(VELOCITY_PORT, recorder)
        client = Client(args.client)
        client.command(f"connect 127.0.0.1:{proxy} Harness")
        # A verified player is told to reconnect, so this first join ends.
        deadline = time.monotonic() + 30
        while client.command("state")["phase"] != "idle":
            if time.monotonic() > deadline:
                break
            time.sleep(0.25)
        reason = client.command("state")["disconnect"]
        (out / "sonar.packets.jsonl").write_text(
            "".join(f"{p}\n" for p in recorder.take()))
        text = log.read_text(errors="replace")
        verdict = [line for line in text.splitlines()
                   if re.search(r"has been verified|has failed|failed the",
                                line)]
        print("\n".join(verdict) or "Sonar gave no verdict")
        print(f"client saw: {reason or 'still connected'}")
        passed = any("verified successfully" in line for line in verdict)
        print("ok" if passed else "FAIL")
        return 0 if passed else 1
    finally:
        if client and client.process.poll() is None:
            client.process.terminate()
        if velocity:
            velocity.terminate()
        server.command("stop")
        server.process.wait(timeout=60)


if __name__ == "__main__":
    sys.exit(main())
