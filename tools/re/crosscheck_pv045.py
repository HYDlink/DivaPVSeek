# -*- coding: utf-8 -*-
"""交叉核对：DivaPVResearch 的 PV045.events.json 中 CHANGE_FIELD 时间/参数与插件扫描器输出一致。

用法：python tools/re/crosscheck_pv045.py <events.json> <扫描器CF行文本文件>
"""
import json
import re
import sys

ev = json.load(open(sys.argv[1], encoding="utf-8"))
items = ev["events"] if isinstance(ev, dict) and "events" in ev else ev
cf = []
for e in items:
    name = e.get("name") or e.get("opcode_name") or e.get("command")
    if name == "CHANGE_FIELD":
        t = e.get("time_seconds", e.get("seconds", e.get("time_s")))
        params = e.get("params", e.get("parameters", e.get("args")))
        p0 = params[0] if isinstance(params, list) else None
        if isinstance(p0, dict):
            p0 = p0.get("value", p0.get("raw"))
        cf.append((float(t), int(p0)))
scan = [(float(a), int(b)) for a, b in re.findall(r"([0-9.]+)/(-?\d+)", open(sys.argv[2], encoding="utf-8").read())]
print(f"事件表 CHANGE_FIELD {len(cf)} 个，扫描器 {len(scan)} 个")
bad = [(i, x, y) for i, (x, y) in enumerate(zip(cf, scan)) if abs(x[0] - y[0]) > 1e-4 or x[1] != y[1]]
print("不一致：", bad[:5] if bad else "无")
sys.exit(0 if len(cf) == len(scan) and not bad else 1)
