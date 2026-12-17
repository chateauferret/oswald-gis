import os
import sys
import time
import signal

if "setup" in sys.argv:
    print("setup-without-credential")
    raise SystemExit(0)

fd_text = os.environ.get("OSWALD_PROVISION_FD")
if fd_text:
    fd = int(fd_text)
    header = os.read(fd, 8)
    if header[:4] == b"OSW1":
        print("provisioned")
    else:
        print("invalid-provisioning", file=sys.stderr)
        raise SystemExit(2)
else:
    print("missing-provision-fd", file=sys.stderr)
    raise SystemExit(3)

if "large" in sys.argv:
    sys.stdout.write("O" * 200000)
    sys.stderr.write("E" * 200000)
    raise SystemExit(7)
if "sleep" in sys.argv:
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    time.sleep(30)
raise SystemExit(0)
