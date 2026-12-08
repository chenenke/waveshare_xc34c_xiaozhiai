import sys, traceback
try:
    import serial, time
    with serial.Serial("COM8", 115200, timeout=2) as s:
        time.sleep(0.3)
        s.reset_input_buffer()
        s.write(b"esreg\n")
        time.sleep(1.0)
        print(s.read(8192).decode("utf-8", "replace"))
except Exception:
    traceback.print_exc()
    sys.exit(1)
