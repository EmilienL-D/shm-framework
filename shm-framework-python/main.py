
import argparse
import subprocess
import sys
import os
import time
from pathlib import Path


# SECTION 1 : PROJECT CONFIGURATION

ROOT_DIRECTORY = Path(__file__).resolve().parent

CONTENT_DIRECTORY = ROOT_DIRECTORY / "content"
SOURCES_DIRECTORY = CONTENT_DIRECTORY / "sources"

SHM_DIRECTORY = SOURCES_DIRECTORY / "shm"

LINKS_FILE = ROOT_DIRECTORY / "links.txt"

# Active child processes
processes = []

# Indicates whether SHM initialization succeeded
shm_initialized = False


# Make the sources directory importable.
if str(SOURCES_DIRECTORY) not in sys.path:
    sys.path.insert(0, str(SOURCES_DIRECTORY))

from shm.shm_manager import _initialize, _unlink_all


# SECTION 2 : PROGRAM CONFIGURATION

def load_programs():
    """
    Read program paths from links.txt.

    Each line must contain a relative path from ROOT_DIRECTORY.
    Empty lines and comments are ignored.
    """

    if not LINKS_FILE.is_file():
        raise FileNotFoundError(
            f"Program links file not found: {LINKS_FILE}"
        )

    programs = []

    with LINKS_FILE.open("r", encoding="utf-8") as file:

        for line_number, line in enumerate(file, start=1):

            line = line.strip()

            # Ignore empty lines and comments
            if not line or line.startswith("#"):
                continue

            # Resolve relative path from project root
            script = (ROOT_DIRECTORY / line).resolve()

            if not script.is_file():
                raise FileNotFoundError(
                    f"Program not found at line {line_number}: {script}"
                )

            programs.append(script)

    if not programs:
        raise ValueError(
            "No programs defined in links.txt"
        )

    return programs


# SECTION 3 : SHARED MEMORY INITIALIZATION

def initialize_shm():
    """
    Initialize shared memory directly from the main process.
    """

    global shm_initialized

    print("\n[MAIN] Initializing shared memory...")

    if not SHM_DIRECTORY.is_dir():
        raise FileNotFoundError(
            f"SHM directory not found: {SHM_DIRECTORY}"
        )

    _initialize()

    shm_initialized = True

    print("[MAIN] Shared memory initialized successfully.\n")


# SECTION 4 : PROGRAM LAUNCHING

def launch_program(script):
    """
    Launch a program as an independent process.
    """

    if not script.is_file():
        raise FileNotFoundError(
            f"Program script not found: {script}"
        )

    name = script.name

    print(f"[MAIN] Launching {name}...")

    # Ensure child processes can import packages from sources.
    environment = os.environ.copy()

    existing_pythonpath = environment.get("PYTHONPATH", "")

    environment["PYTHONPATH"] = (
        str(SOURCES_DIRECTORY)
        + os.pathsep
        + existing_pythonpath
    )

    process = subprocess.Popen(
        [sys.executable, str(script)],
        cwd=SOURCES_DIRECTORY,
        env=environment
    )

    processes.append((name, process))

    print(
        f"[MAIN] {name} launched "
        f"(PID: {process.pid})"
    )


# SECTION 5 : PROCESS MONITORING

def monitor():
    """
    Monitor all child processes.
    Returns as soon as one program terminates.
    """

    print("\n[MAIN] All programs are running.")
    print("[MAIN] Press CTRL+C to stop all programs.\n")

    while True:

        for name, process in processes:

            return_code = process.poll()

            if return_code is not None:

                print(
                    f"[MAIN] {name} terminated "
                    f"(exit code: {return_code})."
                )

                return

        time.sleep(0.2)


# SECTION 6 : PROCESS SHUTDOWN

def stop_all():
    """
    Stop all active child processes.
    First requests graceful termination, then forces termination if needed.
    """

    if not processes:
        return

    print("\n[MAIN] Stopping all programs...")

    # Request termination of every active process.
    for name, process in processes:

        if process.poll() is None:

            print(f"[MAIN] Stopping {name}...")

            process.terminate()

    # Wait for termination, with a timeout.
    for name, process in processes:

        try:
            process.wait(timeout=5)

        except subprocess.TimeoutExpired:

            print(f"[MAIN] Forcing termination of {name}...")

            process.kill()
            process.wait()

    print("[MAIN] All programs have been stopped.")


# SECTION 7 : SHARED MEMORY CLEANUP

def cleanup_shm():
    """
    Remove shared memory after all child processes have terminated.
    """

    global shm_initialized

    if not shm_initialized:
        return

    print("\n[MAIN] Cleaning shared memory...")

    try:
        _unlink_all()

        shm_initialized = False

        print("[MAIN] SHM cleaned successfully.")

    except Exception as error:

        print(f"[MAIN] SHM cleanup error: {error}")

        raise


# SECTION 8 : MAIN EXECUTION

def main():

    parser = argparse.ArgumentParser(
        description="Central manager for project programs."
    )

    parser.parse_args()

    try:

        # Read programs from links.txt
        programs = load_programs()

        print("[MAIN] Programs loaded from links.txt:")

        for script in programs:
            print(f"  - {script}")

        # Initialize shared memory
        initialize_shm()

        # Launch requested programs
        for script in programs:
            launch_program(script)

        # Monitor their execution
        monitor()

    except KeyboardInterrupt:

        print("\n[MAIN] User interruption detected.")

    except Exception as error:

        print(f"\n[MAIN] ERROR: {error}")

    finally:

        # Stop all child processes first
        stop_all()

        # Remove shared memory only after children stop
        cleanup_shm()


if __name__ == "__main__":
    main()
