from shm import SHM

with SHM.connect("demo") as shm:
    shm.set("counter", shm.get("counter") + 1)
    shm.set("message", "Updated by program 1")
    print("[PROG 1] counter =", shm.get("counter"))
