# Packet harness

Plays scripted input through the headless client against a vanilla server and
checks what the client sends, tick by tick.

```
python3 tools/harness/run.py --accept-eula --java /path/to/java25 \
    --server-jar server.jar --client ./VolcanoClient [SCENARIO...]
```

The client must already have downloaded its game assets. Packets and scripts
are left in `harness-out/`. A scenario is a JSON file in `scenarios/`: server
commands to set it up, a tick-indexed input script and the extra checks to run.
The checks only cover things a vanilla client never does; comparing against a
recorded vanilla run is not done yet.

## Anti-bot check

`sonar.py` takes the same jars plus `--velocity-jar` and `--sonar-jar`, and
puts the client through Sonar's verification (gravity, landing, boat and
minecart).
