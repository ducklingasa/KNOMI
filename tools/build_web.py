import gzip
from pathlib import Path
import sys


def main() -> None:
    source, output = map(Path, sys.argv[1:])
    payload = gzip.compress(source.read_bytes(), compresslevel=9, mtime=0)
    if len(payload) > 15 * 1024:
        raise SystemExit(f"Portal exceeds 15 KiB gzip budget: {len(payload)} bytes")
    output.write_bytes(payload)


if __name__ == "__main__":
    main()