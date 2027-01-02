#!/usr/bin/env python3
"""order.py <counts.profdata> <dev.names> <order file>: the functions a counting program has seen, the busiest first, under the names they have
in the last link. The linker puts them next to each other, so that the processor finds what it runs in fewer places.
(dev.names: the port's functions that build.sh renames.)"""
import re, subprocess, sys
text = subprocess.run(['llvm-profdata-22', 'show', '--all-functions', '--counts', sys.argv[1]], capture_output=True, text=True, check=True).stdout
weight = {}
for name, counts in re.findall(r'^  (\S.*):\n(?:    .*\n)*?    Block counts: \[(.*)\]', text, re.M):
    total = sum(map(int, counts.split(', '))) if counts else 0
    if total: name = name.split(';')[-1].replace('@', '..at..'); weight[name] = weight.get(name, 0) + total
renamed = dict(l.split() for l in open(sys.argv[2]))
with open(sys.argv[3], 'w') as f:
    for name in sorted(weight, key=lambda n: (-weight[n], n)):
        f.write(name + '\n')
        if name in renamed: f.write(renamed[name] + '\n')
print(f'{len(weight)} functions in the order of their counts')
