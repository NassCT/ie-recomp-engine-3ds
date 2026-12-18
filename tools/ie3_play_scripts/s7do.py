#!/usr/bin/env python3
"""s7do.py 'cmd1' 'cmd2' ... ; always logs state after; '-s name' takes a shot at the end."""
import sys
sys.path.insert(0, "/home/antigravity/.cache/ie3-play")
from s7lib import *
args = sys.argv[1:]
name = None
if args and args[0] == "-s":
    name = args[1]; args = args[2:]
if args:
    send(args, timeout=600)
if name:
    send([f"shot {name}"])
log_state("now")
