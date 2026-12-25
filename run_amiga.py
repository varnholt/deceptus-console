"""Launch an Amiga build in WinUAE: the one-room prototype, or the opening with --scene tutorial."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / 'tools'))
from amiga_player import main

if __name__ == '__main__':
    raise SystemExit(main())
