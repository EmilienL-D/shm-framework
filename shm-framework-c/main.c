
/* Expose the POSIX functions (shm_open, flock, fork...) on Linux. Ignored on macOS and Windows. */
#define _DEFAULT_SOURCE

#include <ctype.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <errno.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "shm/shm_manager.h"


/* SECTION 1 : PROJECT CONFIGURATION */

/*
ROOT_DIRECTORY (project directory) and BIN_DIRECTORY (directory containing
the executables) are defined by CMake.
*/
#if !defined(ROOT_DIRECTORY) || !defined(BIN_DIRECTORY)
#error "ROOT_DIRECTORY and BIN_DIRECTORY must be defined (see CMakeLists.txt)."
#endif

#define LINKS_FILE ROOT_DIRECTORY "/links.txt"

#ifdef _WIN32
#define EXECUTABLE_SUFFIX ".exe"
#else
#define EXECUTABLE_SUFFIX ""
#endif

#define MAX_PROGRAMS 32
#define PATH_SIZE 1024
#define ERROR_SIZE 512

typedef struct {
    const char *name;
    int finished;
    int return_code;
#ifdef _WIN32
    HANDLE handle;
    unsigned long pid;
#else
    pid_t pid;
#endif
} Process;

/* Programs read from links.txt */
static char programs[MAX_PROGRAMS][PATH_SIZE];
static int program_count = 0;

/* Active child processes */
static Process processes[MAX_PROGRAMS];
static int process_count = 0;

/* Indicates whether SHM initialization succeeded */
static int shm_initialized = 0;

/* Set when the user presses CTRL+C */
static volatile sig_atomic_t interrupted = 0;

/* Message describing the last failure */
static char error_message[ERROR_SIZE] = "";


static void set_error(const char *format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    vsnprintf(error_message, sizeof(error_message), format, arguments);
    va_end(arguments);
}


static void sleep_ms(unsigned int milliseconds)
{
#ifdef _WIN32
    Sleep(milliseconds);
#else
    usleep(milliseconds * 1000);
#endif
}


static const char *file_name(const char *path)
{
    const char *slash = strrchr(path, '/');

    return (slash != NULL) ? slash + 1 : path;
}


static void handle_interrupt(int signal_number)
{
    (void)signal_number;

    interrupted = 1;
}


/* SECTION 2 : PROGRAM CONFIGURATION */

static char *strip(char *text)
{
    char *end;

    while (isspace((unsigned char)*text)) {
        text++;
    }

    end = text + strlen(text);

    while (end > text && isspace((unsigned char)end[-1])) {
        end--;
    }

    *end = '\0';

    return text;
}


static int load_programs(void)
{
    /*
    Read program names from links.txt.

    Each line must contain the name of a program executable (without extension),
    located in the same directory as this executable.
    Empty lines and comments are ignored.
    */

    FILE *file = fopen(LINKS_FILE, "r");
    FILE *executable;
    char buffer[PATH_SIZE];
    char *line;
    int line_number = 0;

    if (file == NULL) {
        set_error("Program links file not found: %s", LINKS_FILE);
        return -1;
    }

    while (fgets(buffer, sizeof(buffer), file) != NULL) {

        line_number++;

        line = strip(buffer);

        /* Ignore empty lines and comments */
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }

        if (program_count >= MAX_PROGRAMS) {
            set_error("Too many programs defined in links.txt (maximum: %d)", MAX_PROGRAMS);
            fclose(file);
            return -1;
        }

        /* Resolve path from the executables directory */
        snprintf(programs[program_count], PATH_SIZE, "%s/%s%s", BIN_DIRECTORY, line, EXECUTABLE_SUFFIX);

        executable = fopen(programs[program_count], "rb");

        if (executable == NULL) {
            set_error("Program not found at line %d: %s", line_number, programs[program_count]);
            fclose(file);
            return -1;
        }

        fclose(executable);

        program_count++;
    }

    fclose(file);

    if (program_count == 0) {
        set_error("No programs defined in links.txt");
        return -1;
    }

    return 0;
}


/* SECTION 3 : SHARED MEMORY INITIALIZATION */

static int initialize_shm(void)
{
    /* Initialize shared memory directly from the main process. */

    printf("\n[MAIN] Initializing shared memory...\n");

    if (shm_initialize() != 0) {
        set_error("%s", shm_last_error());
        return -1;
    }

    shm_initialized = 1;

    printf("[MAIN] Shared memory initialized successfully.\n\n");

    return 0;
}


/* SECTION 4 : PROGRAM LAUNCHING */

static int poll_process(Process *process)
{
    /* Return 1 if the process has terminated (its exit code is then stored), 0 otherwise. */

    if (process->finished) {
        return 1;
    }

#ifdef _WIN32
    DWORD exit_code;

    if (WaitForSingleObject(process->handle, 0) == WAIT_OBJECT_0) {
        GetExitCodeProcess(process->handle, &exit_code);
        CloseHandle(process->handle);

        process->return_code = (int)exit_code;
        process->finished = 1;
    }
#else
    int status;

    if (waitpid(process->pid, &status, WNOHANG) == process->pid) {
        process->return_code = WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
        process->finished = 1;
    }
#endif

    return process->finished;
}


static int launch_program(const char *script)
{
    /* Launch a program as an independent process. */

    Process *process = &processes[process_count];

#ifdef _WIN32
    STARTUPINFOA startup;
    PROCESS_INFORMATION information;
    char command[PATH_SIZE + 2];
#else
    pid_t pid;
#endif

    FILE *file = fopen(script, "rb");

    if (file == NULL) {
        set_error("Program script not found: %s", script);
        return -1;
    }

    fclose(file);

    memset(process, 0, sizeof(*process));
    process->name = file_name(script);

    printf("[MAIN] Launching %s...\n", process->name);

#ifdef _WIN32
    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);

    snprintf(command, sizeof(command), "\"%s\"", script);

    if (!CreateProcessA(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &information)) {
        set_error("Unable to launch %s.", process->name);
        return -1;
    }

    CloseHandle(information.hThread);

    process->handle = information.hProcess;
    process->pid = (unsigned long)information.dwProcessId;
#else
    fflush(stdout);

    pid = fork();

    if (pid < 0) {
        set_error("Unable to launch %s: %s", process->name, strerror(errno));
        return -1;
    }

    if (pid == 0) {
        execl(script, script, (char *)NULL);

        fprintf(stderr, "Unable to launch %s: %s\n", script, strerror(errno));
        _exit(127);
    }

    process->pid = pid;
#endif

    process_count++;

    printf("[MAIN] %s launched (PID: %lu).\n", process->name, (unsigned long)process->pid);

    return 0;
}


/* SECTION 5 : PROCESS MONITORING */

static void monitor(void)
{
    /*
    Monitor all child processes.
    Returns as soon as one program terminates.
    */

    int i;

    printf("\n[MAIN] All programs are running.\n");
    printf("[MAIN] Press CTRL+C to stop all programs.\n\n");

    while (!interrupted) {

        for (i = 0; i < process_count; i++) {

            if (poll_process(&processes[i])) {

                printf(
                    "[MAIN] %s terminated (exit code: %d).\n",
                    processes[i].name,
                    processes[i].return_code
                );

                return;
            }
        }

        sleep_ms(200);
    }
}


/* SECTION 6 : PROCESS SHUTDOWN */

static void terminate_process(Process *process)
{
    /* Request termination (on Windows, termination is always immediate). */
#ifdef _WIN32
    TerminateProcess(process->handle, 1);
#else
    kill(process->pid, SIGTERM);
#endif
}


static void kill_process(Process *process)
{
#ifdef _WIN32
    TerminateProcess(process->handle, 1);
#else
    kill(process->pid, SIGKILL);
#endif
}


static int wait_process(Process *process, int timeout_ms)
{
    /* Wait for termination. A negative timeout waits without limit. */

    int elapsed = 0;

    while (!poll_process(process)) {

        if (timeout_ms >= 0 && elapsed >= timeout_ms) {
            return 0;
        }

        sleep_ms(50);
        elapsed += 50;
    }

    return 1;
}


static void stop_all(void)
{
    /*
    Stop all active child processes.
    First requests graceful termination, then forces termination if needed.
    */

    int i;

    if (process_count == 0) {
        return;
    }

    printf("\n[MAIN] Stopping all programs...\n");

    /* Request termination of every active process. */
    for (i = 0; i < process_count; i++) {

        if (!poll_process(&processes[i])) {

            printf("[MAIN] Stopping %s...\n", processes[i].name);

            terminate_process(&processes[i]);
        }
    }

    /* Wait for termination, with a timeout. */
    for (i = 0; i < process_count; i++) {

        if (!wait_process(&processes[i], 5000)) {

            printf("[MAIN] Forcing termination of %s...\n", processes[i].name);

            kill_process(&processes[i]);
            wait_process(&processes[i], -1);
        }
    }

    printf("[MAIN] All programs have been stopped.\n");
}


/* SECTION 7 : SHARED MEMORY CLEANUP */

static int cleanup_shm(void)
{
    /* Remove shared memory after all child processes have terminated. */

    if (!shm_initialized) {
        return 0;
    }

    printf("\n[MAIN] Cleaning shared memory...\n");

    if (shm_unlink_all() != 0) {
        printf("[MAIN] SHM cleanup error: %s\n", shm_last_error());
        return -1;
    }

    shm_initialized = 0;

    printf("[MAIN] SHM cleaned successfully.\n");

    return 0;
}


/* SECTION 8 : MAIN EXECUTION */

static int run(void)
{
    int i;

    /* Read programs from links.txt */
    if (load_programs() != 0) {
        return -1;
    }

    printf("[MAIN] Programs loaded from links.txt:\n");

    for (i = 0; i < program_count; i++) {
        printf("  - %s\n", programs[i]);
    }

    /* Initialize shared memory */
    if (initialize_shm() != 0) {
        return -1;
    }

    /* Launch requested programs */
    for (i = 0; i < program_count; i++) {

        if (launch_program(programs[i]) != 0) {
            return -1;
        }
    }

    /* Monitor their execution */
    monitor();

    return 0;
}


int main(int argc, char *argv[])
{
    int status = EXIT_SUCCESS;

    if (argc > 1) {

        if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
            printf("usage: main [-h]\n\n");
            printf("Central manager for project programs.\n\n");
            printf("options:\n");
            printf("  -h, --help  show this help message and exit\n");
            return EXIT_SUCCESS;
        }

        fprintf(stderr, "usage: main [-h]\n");
        fprintf(stderr, "main: error: unrecognized arguments: %s\n", argv[1]);
        return 2;
    }

    signal(SIGINT, handle_interrupt);

    if (run() != 0) {
        printf("\n[MAIN] ERROR: %s\n", error_message);
        status = EXIT_FAILURE;
    }
    else if (interrupted) {
        printf("\n[MAIN] User interruption detected.\n");
    }

    /* Stop all child processes first */
    stop_all();

    /* Remove shared memory only after children stop */
    if (cleanup_shm() != 0) {
        status = EXIT_FAILURE;
    }

    return status;
}
