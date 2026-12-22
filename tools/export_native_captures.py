"""Export annotated FCEUX storage for the standalone native integration test.

Explicit development step only: neither Python nor FCEUX is a native build or
game dependency. This format preserves storage, not the original beam/APU phase.
"""
import argparse
from pathlib import Path
from check_capture_frames import write_frames

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--saves', type=Path, default=Path('golgo_saves'))
parser.add_argument('--output', type=Path, required=True)
args = parser.parse_args()
write_frames(args.saves, args.output, ppu=True)
print(f'Exported {len(list(args.saves.glob("*.fcs")))} storage contexts to {args.output}')
