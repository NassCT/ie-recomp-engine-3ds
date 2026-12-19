#!/usr/bin/env python3
"""Swaps two players on the formation screen shown now, then leaves it with B (Finish).

Usage: swap.py X,Y:MOVES [X,Y:MOVES ...] [--stay]
  X,Y:MOVES  the field player at X,Y (touch, then A picks him up), carried with the d-pad (comma separated)
             onto the player to swap with, A. See ie3lib.formation_swap.
  --stay     stay on the screen (no B), for a look first

Chapter 2, before the match against Australia: swap.py 120,58:right,right (Hobbes to the bench, Froste on).
Screenshots: ctl/swap_before.png, ctl/swap_after.png."""
import sys

import ie3lib as m

specs = [a for a in sys.argv[1:] if not a.startswith("--")]
if not specs:
    sys.exit(__doc__)
m.send(["wait 20g", "shot swap_before"])
for spec in specs:
    m.formation_swap(spec)
m.send(["shot swap_after"] + ([] if "--stay" in sys.argv else ["hold b 3g", "wait 40g"]))
m.log_state("SWAP")
