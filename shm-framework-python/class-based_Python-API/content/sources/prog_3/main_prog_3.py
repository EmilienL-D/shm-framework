from shm import SHM

with SHM.connect("demo") as shm:
    shm.set("status", {"program": 3, "running": True})
    print("[PROG 3] status =", shm.get("status"))
