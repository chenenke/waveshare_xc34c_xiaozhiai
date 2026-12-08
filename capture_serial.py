import serial, time

port = "COM8"
out = r"D:\hardware\p4xiao\output_serial.txt"

with open(out, "w", encoding="utf-8", errors="replace") as f, \
     serial.Serial(port, 115200, timeout=1) as s:
    print("capturing 120s", flush=True)
    t_end = time.time() + 120
    while time.time() < t_end:
        data = s.read(4096)
        if data:
            f.write(data.decode("utf-8", "replace"))
            f.flush()
    print("done", flush=True)
