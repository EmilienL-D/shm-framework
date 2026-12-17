#define _DEFAULT_SOURCE

#include <ctype.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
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
#define LINKS_FILE ROOT_DIRECTORY "/links.txt"

#ifdef _WIN32
#define EXECUTABLE_SUFFIX ".exe"
#else
#define EXECUTABLE_SUFFIX ""
#endif

#define MAX_PROGRAMS 16
#define PATH_SIZE 512

typedef struct {
    char path[PATH_SIZE];
#ifdef _WIN32
    HANDLE handle;
#else
    pid_t pid;
#endif
} Program;

/* Programs read from links.txt, then launched as independent processes */
static Program programs[MAX_PROGRAMS];
static int program_count = 0;

/* Set when the user presses CTRL+C */
static volatile sig_atomic_t interrupted = 0;


static void handle_interrupt(int signal_number)
{
    (void)signal_number;

    interrupted = 1;
}


static void sleep_ms(unsigned int milliseconds)
{
#ifdef _WIN32
    Sleep(milliseconds);
#else
    usleep(milliseconds * 1000);
#endif
}


/* SECTION 2 : PROGRAM CONFIGURATION */

static int load_programs(void)
{
    /*
    Read program names from links.txt.

    Each line must contain the name of a program executable (without extension),
    located in the same directory as this executable.
    Empty lines and comments are ignored.
    */

    FILE *file = fopen(LINKS_FILE, "r");
    char line[128];
    size_t length;

    if (file == NULL) {
        printf("[MAIN] ERROR: Program links file not found: %s\n", LINKS_FILE);
        return -1;
    }

    while (fgets(line, sizeof(line), file) != NULL && program_count < MAX_PROGRAMS) {

        /* Remove the end of line and the spaces around the name */
        length = strlen(line);

        while (length > 0 && isspace((unsigned char)line[length - 1])) {
            line[--length] = '\0';
        }

        /* Ignore empty lines and comments */
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }

        snprintf(programs[program_count].path, PATH_SIZE, "%s/%s%s", BIN_DIRECTORY, line, EXECUTABLE_SUFFIX);

        program_count++;
    }

    fclose(file);

    if (program_count == 0) {
        printf("[MAIN] ERROR: No programs defined in links.txt\n");
        return -1;
    }

    return 0;
}


/* SECTION 3 : SHARED MEMORY INITIALIZATION */

static int initialize_shm(void)
{
    /* Create shared memory directly from the main process. */

    printf("\n[MAIN] Initializing shared memory...\n");

    if (shm_create() != 0) {
        return -1;
    }

    printf("[MAIN] Shared memory initialized successfully.\n\n");

    return 0;
}


/* SECTION 4 : PROGRAM LAUNCHING */

static int launch_program(Program *program)
{
    /* Launch a program as an independent process. */

    printf("[MAIN] Launching %s...\n", program->path);

#ifdef _WIN32
    STARTUPINFOA startup;
    PROCESS_INFORMATION information;
    char command[PATH_SIZE + 2];

    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);

    snprintf(command, sizeof(command), "\"%s\"", program->path);

    if (!CreateProcessA(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &information)) {
        printf("[MAIN] ERROR: Unable to launch %s\n", program->path);
        return -1;
    }

    CloseHandle(information.hThread);

    program->handle = information.hProcess;
#else
    fflush(stdout);

    program->pid = fork();

    if (program->pid < 0) {
        printf("[MAIN] ERROR: Unable to launch %s\n", program->path);
        return -1;
    }

    if (program->pid == 0) {
        execl(program->path, program->path, (char *)NULL);

        /* Only reached if the program could not be started */
        fprintf(stderr, "Unable to launch %s\n", program->path);
        _exit(127);
    }
#endif

    return 0;
}


/* SECTION 5 : PROCESS MONITORING */

static int is_running(Program *program)
{
#ifdef _WIN32
    return WaitForSingleObject(program->handle, 0) == WAIT_TIMEOUT;
#else
    return waitpid(program->pid, NULL, WNOHANG) == 0;
#endif
}


static void monitor(void)
{
    /*
    Monitor all programs.
    Returns as soon as one program terminates.
    */

    int i;

    printf("\n[MAIN] All programs are running.\n");
    printf("[MAIN] Press CTRL+C to stop all programs.\n\n");

    while (!interrupted) {

        for (i = 0; i < program_count; i++) {

            if (!is_running(&programs[i])) {
                printf("[MAIN] %s terminated.\n", programs[i].path);
                return;
            }
        }

        sleep_ms(200);
    }

    printf("\n[MAIN] User interruption detected.\n");
}


/* SECTION 6 : PROCESS SHUTDOWN */

static void stop_all(int launched)
{
    /* Stop all the programs that have been launched, then wait for their termination. */

    int i;

    printf("\n[MAIN] Stopping all programs...\n");

    for (i = 0; i < launched; i++) {

        if (is_running(&programs[i])) {
#ifdef _WIN32
            TerminateProcess(programs[i].handle, 1);
#else
            kill(programs[i].pid, SIGTERM);
#endif
        }

#ifdef _WIN32
        WaitForSingleObject(programs[i].handle, INFINITE);
        CloseHandle(programs[i].handle);
#else
        waitpid(programs[i].pid, NULL, 0);
#endif
    }

    printf("[MAIN] All programs have been stopped.\n");
}


/* SECTION 7 : SHARED MEMORY CLEANUP */

static void cleanup_shm(void)
{
    /* Remove shared memory after all child processes have terminated. */

    printf("\n[MAIN] Cleaning shared memory...\n");

    shm_destroy();

    printf("[MAIN] SHM cleaned successfully.\n");
}


/* SECTION 8 : MAIN EXECUTION */

int main(void)
{
    int launched = 0;
    int status = EXIT_FAILURE;

    signal(SIGINT, handle_interrupt);

    /* Read programs from links.txt */
    if (load_programs() != 0) {
        return status;
    }

    /* Initialize shared memory */
    if (initialize_shm() != 0) {
        return status;
    }

    /* Launch requested programs */
    while (launched < program_count && launch_program(&programs[launched]) == 0) {
        launched++;
    }

    /* Monitor their execution */
    if (launched == program_count) {
        monitor();
        status = EXIT_SUCCESS;
    }

    /* Stop all child processes first */
    stop_all(launched);

    /* Remove shared memory only after children stop */
    cleanup_shm();

    return status;
}
