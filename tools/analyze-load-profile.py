#!/usr/bin/env python3
"""Summarize cumulative diagnostic counters; durations may overlap across threads.
Usage: python3 tools/analyze-load-profile.py dm_ps4.log
"""
import re,sys
from pathlib import Path

def records(text):
    out=[];cur=None
    for line in text.splitlines():
        if line.startswith('[load-sample] '):
            cur=dict(re.findall(r'(\w+)=([^ ]+)',line));cur['totals']={};out.append(cur)
        elif line.startswith('[load-total] ') and cur:
            row=dict(re.findall(r'(\w+)=([^ ]+)',line));kind=row.pop('kind')
            cur['totals'][kind]={k:int(v)for k,v in row.items()}
    return [r for r in out if len(r['totals'])==11]

def main():
    rows=records(Path(sys.argv[1]).read_text(errors='replace'))
    if not rows:raise SystemExit('No complete [load-sample] records found')
    print('Event                            elapsed_s  process_CPU_s frames read_MiB read_wall_s read_CPU_s file_lock_s')
    for r in rows:
        if r['event']=='tick':continue
        t=r['totals'];read={k:sum(t[n][k]for n in ('read','vpk-read','loose-read'))for k in ('bytes','wall_us','cpu_us')};cpu=f"{int(r['process_cpu_us'])/1e6:.3f}" if r['cpu_valid']=='1' else 'unavailable'
        print(f"{r['event']:32} {int(r['wall_us'])/1e6:9.3f} {cpu:>14} {int(r['frames']):6} {read['bytes']/1048576:8.2f} {read['wall_us']/1e6:11.3f} {read['cpu_us']/1e6:10.3f} {(t['read-lock']['wall_us']+t['steam-lock']['wall_us'])/1e6:11.3f}")
    print('\nLast snapshot operation totals (thread sums, not additive wall-time phases):')
    for kind,t in rows[-1]['totals'].items():
        print(f"{kind:12} calls={t['calls']} wall={t['wall_us']/1e6:.3f}s CPU={t['cpu_us']/1e6:.3f}s max={t['max_us']/1000:.3f}ms cpu_missing={t['cpu_missing']}")
    print('\nRead wall minus CPU includes scheduling and stdio waiting, not only physical disk latency.')
    print('Path/open/DLL spans can nest; counters appear when operations finish. Process CPU includes all threads.')
if __name__=='__main__':main()
