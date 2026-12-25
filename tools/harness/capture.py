"""Proxy between the client and an offline-mode server that records the play
packets the harness cares about, grouped into client ticks. Protocol 775."""
import socket
import struct
import threading
import time
import zlib

SERVERBOUND = {
    0x00: "accept_teleport", 0x0D: "tick_end", 0x1E: "pos", 0x1F: "pos_rot",
    0x20: "rot", 0x21: "status", 0x2A: "player_command", 0x2B: "player_input",
    0x2D: "pong", 0x35: "set_carried_item", 0x3F: "swing", 0x22: "vehicle_move", 0x23: "steer_boat", 0x1C: "keep_alive",
}
CLIENTBOUND = {0x2C: "keep_alive", 0x6B: "set_passengers", 0x01: "spawn_entity", 0x02: "animate", 0x3D: "ping", 0x69: "set_held_slot", 0x48: "teleport", 0x65: "set_velocity"}
INPUT_BITS = ["forward", "backward", "left", "right", "jump", "sneak", "sprint"]


def read_varint(data, offset):
    value = shift = 0
    while True:
        byte = data[offset]
        offset += 1
        value |= (byte & 0x7F) << shift
        if not byte & 0x80:
            return value, offset
        shift += 7


def decode(name, body):
    def flags(offset):
        return {"ground": bool(body[offset] & 1),
                "collided": bool(body[offset] & 2)}

    if name == "pos":
        x, y, z = struct.unpack_from(">ddd", body)
        return {"x": x, "y": y, "z": z, **flags(24)}
    if name == "pos_rot":
        x, y, z, yaw, pitch = struct.unpack_from(">dddff", body)
        return {"x": x, "y": y, "z": z, "yaw": yaw, "pitch": pitch, **flags(32)}
    if name == "rot":
        yaw, pitch = struct.unpack_from(">ff", body)
        return {"yaw": yaw, "pitch": pitch, **flags(8)}
    if name == "status":
        return flags(0)
    if name == "player_input":
        return {key: bool(body[0] >> bit & 1)
                for bit, key in enumerate(INPUT_BITS)}
    if name == "player_command":
        _, offset = read_varint(body, 0)
        action, _ = read_varint(body, offset)
        return {"action": action}
    return {}


class Recorder:
    def __init__(self):
        self.lock = threading.Lock()
        self.packets = []
        self.tick = 0

    def add(self, sender, name, fields):
        with self.lock:
            self.packets.append({"tick": self.tick, "time": time.monotonic(),
                                 "from": sender, "name": name, **fields})
            if name == "tick_end":
                self.tick += 1

    def take(self):
        with self.lock:
            packets, self.packets = self.packets, []
            return packets


class Connection:
    """One proxied connection. Packets are forwarded untouched."""

    def __init__(self, client, server, recorder):
        self.sockets = (client, server)
        self.recorder = recorder
        self.compressed = False
        self.state = "handshake"
        for source, target, sender in ((client, server, "client"),
                                       (server, client, "server")):
            threading.Thread(target=self.pump, args=(source, target, sender),
                             daemon=True).start()

    def pump(self, source, target, sender):
        buffer = b""
        try:
            while data := source.recv(65536):
                buffer += data
                while True:
                    try:
                        length, start = read_varint(buffer, 0)
                    except IndexError:
                        break
                    if len(buffer) < start + length:
                        break
                    # Inspected first: the other side may answer at once.
                    self.inspect(sender, buffer[start:start + length])
                    target.sendall(buffer[:start + length])
                    buffer = buffer[start + length:]
        except OSError:
            pass
        for side in self.sockets:
            try:
                side.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass

    def inspect(self, sender, frame):
        if self.compressed:
            size, offset = read_varint(frame, 0)
            frame = frame[offset:]
            if size:
                frame = zlib.decompress(frame)
        packet, offset = read_varint(frame, 0)
        body = frame[offset:]

        if self.state == "handshake" and sender == "client":
            self.state = "login"
        elif self.state == "login":
            if sender == "server" and packet == 0x03:
                self.compressed = True
            elif sender == "client" and packet == 0x03:
                self.state = "configuration"
        elif self.state == "configuration":
            if sender == "client" and packet == 0x03:
                self.state = "play"
        elif self.state == "play":
            table = SERVERBOUND if sender == "client" else CLIENTBOUND
            if sender == "client" and packet == 0x10:
                self.state = "configuration"
            elif name := table.get(packet):
                self.recorder.add(sender, name,
                                  decode(name, body) if sender == "client"
                                  else {})


def start_proxy(server_port, recorder):
    """Listens on a free loopback port and returns it."""
    listener = socket.create_server(("127.0.0.1", 0))

    def accept():
        while True:
            client, _ = listener.accept()
            server = socket.create_connection(("127.0.0.1", server_port))
            for side in (client, server):
                side.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            Connection(client, server, recorder)

    threading.Thread(target=accept, daemon=True).start()
    return listener.getsockname()[1]
