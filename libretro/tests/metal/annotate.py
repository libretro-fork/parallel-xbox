#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What Metal said, as annotations of a GitHub run: those are read without
signing in, a log is not.

   annotate.py <title> <log>

Every message a test (test-air-metal.c) or the core wrote of what Metal
refused, whole, however many lines it has; those that say the same are one,
with the number of them. Prints nothing where nothing was refused. A step has
ten annotations at most, so the messages share nine.
"""
import re
import sys

REFUSED = re.compile(r"refused: |no library: |no pipeline state: |no function in the library|not translated: "
                     r"|command buffer failed: |nv2a: metal: no |failed assertion|MTLReport|MTLDebug|MTLValidate"
                     r"|^FAIL|^harness: (?!Metal device)")
# where the next message begins
OTHER = re.compile(r"^\[core |^harness: |^\S+: no |^\S+ with \S+: no |^\d+ of \d+ states|^\w+=|^metal: |^FAIL")
ROOM, MOST = 30000, 9

title, log = sys.argv[1], open(sys.argv[2], errors="replace").read().splitlines()
said, order, at = {}, [], 0
while at < len(log):
    if not REFUSED.search(log[at]):
        at += 1
        continue
    lines = [log[at]]
    at += 1
    while at < len(log) and not OTHER.search(log[at]) and not REFUSED.search(log[at]):
        lines.append(log[at])
        at += 1
    text = "\n".join(lines).strip()
    # the same but for a function's name, an address, a time
    same = re.sub(r"0x[0-9a-f]+|\d+", "#", re.sub(r"^\S+( with \S+)?: (?=no )", "", text))
    if same not in said:
        order.append(same)
        said[same] = [text, 0]
    said[same][1] += 1

parts, part = [], ""
for same in order:
    text, times = said[same]
    text = ("%d times: " % times if times > 1 else "") + text[:ROOM - 40]
    if part and len(part) + len(text) > ROOM:
        parts.append(part)
        part = ""
    part += text + "\n"
if part:
    parts.append(part)
for n, part in enumerate(parts[:MOST]):
    if n == MOST - 1 and len(parts) > MOST:
        part += "(and %d times as much)\n" % (len(parts) - MOST)
    print("::error title=%s::%s" % (title.replace(",", " ").replace(":", " "),
                                   part.replace("%", "%25").replace("\r", "").replace("\n", "%0A")))
