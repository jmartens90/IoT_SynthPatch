# Is there a page in this picture of the screen, or is it one empty colour? Reads the raw picture of `screencap`:
# width, height, format, colour space (4 bytes each), then 4 bytes for every dot.
import struct, sys

data = open(sys.argv[1], "rb").read()
w, h = struct.unpack("<II", data[:8])
dots = data[len(data) - w * h * 4:]
count = {}
for y in range(h // 10, h * 9 // 10, 3):  # without the bars of the phone itself
    for x in range(0, w, 3):
        i = (y * w + x) * 4
        c = dots[i:i + 3]
        count[c] = count.get(c, 0) + 1
total = sum(count.values())
other = 1 - max(count.values()) / total
print(f"      {other:.1%} of the screen is not the background")
sys.exit(0 if other > 0.01 else 1)
