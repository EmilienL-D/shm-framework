from shm import SHM

with SHM.connect("demo") as shm:
    print("[PROG 2] message =", shm.get("message"))
    print("[PROG 2] counter =", shm.get("counter"))
