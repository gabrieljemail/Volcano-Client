#!/usr/bin/env python3
"""Runs the scenarios: vanilla server, capture proxy and headless client.

Needs a vanilla 26.1.2 server jar, Java 25, and a built client that already
has its game assets. --accept-eula agrees to Minecraft's EULA
(https://aka.ms/MinecraftEULA) for the server this starts."""
import argparse
import json
import pathlib
import socket
import subprocess
import sys
import time

import capture
import checks

HERE = pathlib.Path(__file__).resolve().parent
PORT = 25599
PROPERTIES = f"""online-mode=false
server-ip=127.0.0.1
server-port={PORT}
level-type=minecraft\\:flat
difficulty=peaceful
gamemode=survival
spawn-protection=0
view-distance=6
generate-structures=false
"""


class Server:
    def __init__(self, java, jar, folder):
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "eula.txt").write_text("eula=true\n")
        (folder / "server.properties").write_text(PROPERTIES)
        self.log = folder / "harness-server.log"
        with open(self.log, "w") as log:
            self.process = subprocess.Popen(
                [java, "-Xmx2G", "-jar", str(jar.resolve()), "nogui"],
                cwd=folder, stdin=subprocess.PIPE, stdout=log, stderr=log,
                text=True)
        self.wait_for("Done (", 180)

    def wait_for(self, text, seconds):
        deadline = time.monotonic() + seconds
        while text not in self.log.read_text(errors="replace"):
            if self.process.poll() is not None or time.monotonic() > deadline:
                sys.exit(f"server: no '{text}', see {self.log}")
            time.sleep(0.5)

    def command(self, line):
        self.process.stdin.write(line + "\n")
        self.process.stdin.flush()


class Client:
    def __init__(self, path):
        self.folder = path.resolve().parent
        control = self.folder / "volcano-control.txt"
        control.unlink(missing_ok=True)
        with open(self.folder / "harness-client.log", "w") as log:
            self.process = subprocess.Popen(
                [str(path.resolve()), "--headless"], stdout=log, stderr=log)
        deadline = time.monotonic() + 30
        while not (control.exists() and len(control.read_text().split()) == 2):
            if self.process.poll() is not None or time.monotonic() > deadline:
                sys.exit("the client didn't start, see harness-client.log")
            time.sleep(0.1)
        port, token = control.read_text().split()
        self.socket = socket.create_connection(("127.0.0.1", int(port)))
        self.replies = self.socket.makefile("r")
        self.socket.sendall((token + "\n").encode())

    def command(self, line):
        self.socket.sendall((line + "\n").encode())
        reply = json.loads(self.replies.readline())
        if "error" in reply:
            sys.exit(f"client: {line}: {reply['error']}")
        return reply


def run_scenario(path, server, client, recorder, out):
    scenario = json.loads(path.read_text())
    for line in ["fill -8 -60 -8 8 -55 8 air", *scenario.get("setup", []),
                 "tp Harness 0.5 -60 0.5 0 0"]:
        server.command(line)
    client.command("look 0 0")
    time.sleep(2)
    recorder.take()
    script = out / f"{path.stem}.script.json"
    script.write_text(json.dumps({"ticks": scenario["ticks"],
                                  "steps": scenario["steps"]}))
    client.command(f"run-script {script}")
    packets = recorder.take()
    (out / f"{path.stem}.packets.jsonl").write_text(
        "".join(json.dumps(p) + "\n" for p in packets))
    return checks.run(packets, scenario)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--client", type=pathlib.Path, required=True)
    parser.add_argument("--server-jar", type=pathlib.Path, required=True)
    parser.add_argument("--java", default="java")
    parser.add_argument("--work", type=pathlib.Path,
                        default=pathlib.Path("harness-out"))
    parser.add_argument("--accept-eula", action="store_true", required=True)
    parser.add_argument("scenarios", nargs="*")
    args = parser.parse_args()

    out = args.work.resolve()
    paths = [HERE / "scenarios" / f"{name}.json" for name in args.scenarios]
    paths = paths or sorted((HERE / "scenarios").glob("*.json"))
    server = Server(args.java, args.server_jar, out / "server")
    client = None
    failed = False
    try:
        recorder = capture.Recorder()
        proxy = capture.start_proxy(PORT, recorder)
        client = Client(args.client)
        client.command(f"connect 127.0.0.1:{proxy} Harness")
        client.command("wait-for loaded --timeout 60")
        for path in paths:
            results = run_scenario(path, server, client, recorder, out)
            print(path.stem)
            for check, problems in results.items():
                failed = failed or bool(problems)
                print(f"  {'FAIL' if problems else 'ok  '} {check}"
                      + "".join(f": {p}" for p in problems))
    finally:
        if client and client.process.poll() is None:
            client.process.terminate()
        server.command("stop")
        server.process.wait(timeout=60)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
