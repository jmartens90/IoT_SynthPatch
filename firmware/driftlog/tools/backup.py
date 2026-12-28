"""Download the whole drift log from the module as CSV (a backup you can open in Excel/Python).

    python backup.py                     # uses http://synthpatch.local
    python backup.py 192.168.129.57      # or the IP

Writes driftlog_<date>_<time>.csv next to this script. Only the Python standard library is used.
"""
import datetime
import pathlib
import sys
import urllib.request

host = sys.argv[1] if len(sys.argv) > 1 else "synthpatch.local"
out = pathlib.Path(__file__).with_name(f"driftlog_{datetime.datetime.now():%Y%m%d_%H%M}.csv")
with urllib.request.urlopen(f"http://{host}/log.csv", timeout=120) as r, open(out, "wb") as f:
    n = 0
    while chunk := r.read(65536):
        f.write(chunk)
        n += len(chunk)
print(f"saved {out} ({n / 1024:.0f} KB)")
