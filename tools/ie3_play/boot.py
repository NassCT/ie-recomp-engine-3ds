import ie3lib as m
st = m.log_state("B0")
if st["mgr"] not in ("Adventure", "Play"):
    m.send(["wait 240g", "hold a 4g", "wait 40g", "hold a 4g", "wait 55g", "hold a 4g", "wait 85g", "hold a 4g", "wait 45g"])
    for k in range(40):
        st = m.get_state()
        if st["mgr"] == "Adventure":
            break
        m.send(["hold a 3g", "wait 20g"])
m.send(["wait 30g", "shot nav0"])
m.log_state("B1")
