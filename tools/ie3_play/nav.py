import sys, ie3lib as m
cmds = sys.argv[1:-1]; shot = sys.argv[-1]
m.send(cmds + ["wait 20g", f"shot {shot}"])
m.log_state("N")
