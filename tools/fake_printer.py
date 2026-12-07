"""Serve captured printer telemetry without executing incoming commands."""

import argparse
import asyncio
import json
from pathlib import Path

from websockets.asyncio.server import serve
from websockets.exceptions import ConnectionClosed


def load_capture(path):
    segments = []
    segment = None
    last_end = None
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        if not line.strip():
            continue
        event = json.loads(line)
        kind = event.get("type")
        if kind == "open":
            if segment is not None:
                segments.append(segment)
            start = event["t"]
            segment = (0 if last_end is None else max(0, start - last_end), start, [])
        elif kind == "connect_failed":
            if last_end is None:
                last_end = event["t"]
        elif segment is not None and kind in ("rx", "close", "note"):
            segment[2].append(event)
            if kind == "close":
                segments.append(segment)
                last_end = event["t"]
                segment = None
    if segment is not None:
        segments.append(segment)
    if not segments:
        raise ValueError("capture contains no open connections")
    return segments


class Replay:
    def __init__(self, segments, args):
        self.segments = iter(segments)
        self.args = args
        self.next_segment = next(self.segments, None)
        self.ready_at = 0
        self.active = False

    def process_request(self, connection, _request):
        if self.active or self.next_segment is None or asyncio.get_running_loop().time() < self.ready_at:
            return connection.respond(503, "Printer offline\n")
        return None

    async def send(self, connection, text):
        if self.args.fragment and len(text) > 1:
            middle = len(text) // 2
            await connection.send([text[:middle], text[middle:]])
        else:
            await connection.send(text)

    async def handle(self, connection):
        if self.active or self.next_segment is None:
            await connection.close(1013)
            return
        self.active = True
        _, start, events = self.next_segment
        loop = asyncio.get_running_loop()
        try:
            if self.args.oversize:
                await self.send(connection, json.dumps({"syntheticList": "x" * self.args.oversize}))
            if self.args.ok:
                await connection.send("ok")
            if self.args.heartbeat:
                await connection.send('{"ModeCode":"heart_beat"}')
                try:
                    reply = await asyncio.wait_for(connection.recv(), 3)
                    print(f"Heartbeat acknowledged: {reply == 'ok'}", flush=True)
                except TimeoutError:
                    print("Heartbeat not acknowledged", flush=True)
            if self.args.silence:
                await asyncio.sleep(self.args.silence)
            if self.args.close is not None:
                await connection.close(self.args.close)
                return
            started = loop.time()
            for event in events:
                await asyncio.sleep(max(0, started + (event["t"] - start) / (1000 * self.args.speed) - loop.time()))
                if event["type"] == "rx" and isinstance(event.get("data"), str):
                    await self.send(connection, event["data"])
                elif event["type"] == "note":
                    print(event.get("text", event.get("data", "")), flush=True)
                elif event["type"] == "close":
                    code = event.get("code", 1000)
                    if code in (1005, 1006, 1015):
                        connection.transport.abort()
                    else:
                        await connection.close(code, event.get("reason", ""))
                    return
        except ConnectionClosed:
            pass
        finally:
            self.next_segment = next(self.segments, None)
            if self.next_segment is not None:
                self.ready_at = loop.time() + self.next_segment[0] / (1000 * self.args.speed)
            self.active = False


async def run(args):
    replay = Replay(load_capture(args.capture), args)
    async with serve(replay.handle, args.host, args.port, compression=None, ping_interval=None,
                     process_request=replay.process_request):
        print(f"Replay listening on ws://{args.host}:{args.port}/", flush=True)
        await asyncio.Future()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=9999)
    parser.add_argument("--speed", type=int, choices=range(1, 51), default=1, metavar="1..50")
    parser.add_argument("--oversize", type=int, choices=range(1, 2_000_001), metavar="bytes")
    parser.add_argument("--silence", type=float, default=0, metavar="seconds")
    parser.add_argument("--fragment", action="store_true")
    parser.add_argument("--heartbeat", action="store_true")
    parser.add_argument("--ok", action="store_true")
    parser.add_argument("--close", type=int, choices=(1000, 1001, 1011, 1012, 1013))
    args = parser.parse_args()
    if args.silence < 0:
        parser.error("--silence must not be negative")
    try:
        asyncio.run(run(args))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()