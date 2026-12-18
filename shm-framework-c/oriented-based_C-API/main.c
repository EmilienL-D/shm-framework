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
#include <errno.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "shm.h"

#define LINKS_FILE ROOT_DIRECTORY "/links.txt"
#define MAX_PROGRAMS 16
#define PATH_SIZE 512

#ifdef _WIN32
#define EXECUTABLE_SUFFIX ".exe"
#else
#define EXECUTABLE_SUFFIX ""
#endif

typedef struct {
    char path[PATH_SIZE];
    int launched;
    int finished;
#ifdef _WIN32
    HANDLE handle;
#else
    pid_t pid;
#endif
} Program;

static Program programs[MAX_PROGRAMS];
static size_t program_count;
static SHM demo = SHM_INITIALIZER;
static SHM metrics = SHM_INITIALIZER;
static volatile sig_atomic_t interrupted;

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

static int load_programs(void)
{
    FILE *file = fopen(LINKS_FILE, "r");
    char line[128];

    if (file == NULL) {
        fprintf(stderr, "[MAIN] ERROR: Cannot open %s\n", LINKS_FILE);
        return -1;
    }

    while (fgets(line, sizeof(line), file) != NULL) {
        size_t length = strlen(line);
        char path[PATH_SIZE];
        int written;

        while (length > 0 && isspace((unsigned char)line[length - 1])) {
            line[--length] = '\0';
        }
        while (length > 0 && isspace((unsigned char)line[0])) {
            memmove(line, line + 1, length--);
            line[length] = '\0';
        }
        if (length == 0 || line[0] == '#') continue;
        if (program_count >= MAX_PROGRAMS) {
            fprintf(stderr, "[MAIN] ERROR: Too many programs in links.txt\n");
            fclose(file);
            return -1;
        }

        written = snprintf(path, sizeof(path), "%s/%s%s", BIN_DIRECTORY,
                           line, EXECUTABLE_SUFFIX);
        if (written < 0 || (size_t)written >= sizeof(path)) {
            fprintf(stderr, "[MAIN] ERROR: Program path is too long\n");
            fclose(file);
            return -1;
        }
        written = snprintf(programs[program_count].path, PATH_SIZE, "%s", path);
        if (written < 0 || written >= PATH_SIZE) {
            fclose(file);
            return -1;
        }
        program_count++;
    }
    fclose(file);

    if (program_count == 0) {
        fprintf(stderr, "[MAIN] ERROR: No programs are listed in links.txt\n");
        return -1;
    }
    return 0;
}

static int initialize_shm(void)
{
    const SHMVariable demo_schema[] = {
        SHM_VARIABLE("counter", SHM_INT(0)),
        SHM_VARIABLE("message", SHM_STRING("Hello from main")),
        SHM_VARIABLE("status", SHM_STRING("ready"))
    };
    const SHMVariable metrics_schema[] = {
        SHM_VARIABLE("temperature", SHM_DOUBLE(0.0)),
        SHM_VARIABLE("active", SHM_BOOL(0)),
        SHM_BYTES_VARIABLE("image", 1920u * 1080u * 3u)
    };

    printf("[MAIN] Creating SHM 'demo'...\n");
    if (SHM_create(&demo, "demo", demo_schema,
                   sizeof(demo_schema) / sizeof(demo_schema[0])) != 0) {
        return -1;
    }

    printf("[MAIN] Creating SHM 'metrics' with a different schema...\n");
    if (SHM_create(&metrics, "metrics", metrics_schema,
                   sizeof(metrics_schema) / sizeof(metrics_schema[0])) != 0) {
        demo.destroy(&demo);
        return -1;
    }
    return 0;
}

static int launch_program(Program *program)
{
    printf("[MAIN] Launching %s...\n", program->path);
#ifdef _WIN32
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    char command[PATH_SIZE + 2];

    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    snprintf(command, sizeof(command), "\"%s\"", program->path);
    if (!CreateProcessA(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL,
                        &startup, &process)) {
        fprintf(stderr, "[MAIN] ERROR: Unable to launch %s\n", program->path);
        return -1;
    }
    CloseHandle(process.hThread);
    program->handle = process.hProcess;
#else
    fflush(stdout);
    program->pid = fork();
    if (program->pid < 0) {
        fprintf(stderr, "[MAIN] ERROR: Unable to launch %s\n", program->path);
        return -1;
    }
    if (program->pid == 0) {
        execl(program->path, program->path, (char *)NULL);
        perror("[MAIN] Unable to execute child process");
        _exit(127);
    }
#endif
    program->launched = 1;
    return 0;
}

static int monitor_programs(void)
{
    size_t remaining = program_count;

    printf("\n[MAIN] All programs are running. Press CTRL+C to stop.\n\n");
    while (remaining > 0 && !interrupted) {
        size_t i;
        for (i = 0; i < program_count; i++) {
            Program *program = &programs[i];
            if (!program->launched || program->finished) continue;
#ifdef _WIN32
            if (WaitForSingleObject(program->handle, 0) == WAIT_OBJECT_0) {
                DWORD exit_code = 1;
                GetExitCodeProcess(program->handle, &exit_code);
                CloseHandle(program->handle);
                program->finished = 1;
                remaining--;
                printf("[MAIN] %s terminated (exit code: %lu).\n",
                       program->path, (unsigned long)exit_code);
                if (exit_code != 0) return -1;
            }
#else
            {
                int status;
                pid_t result = waitpid(program->pid, &status, WNOHANG);
                if (result == program->pid) {
                    program->finished = 1;
                    remaining--;
                    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
                        fprintf(stderr, "[MAIN] %s failed.\n", program->path);
                        return -1;
                    }
                    printf("[MAIN] %s terminated successfully.\n",
                           program->path);
                } else if (result < 0) {
                    if (errno == EINTR) continue;
                    perror("[MAIN] waitpid");
                    return -1;
                }
            }
#endif
        }
        if (remaining > 0) sleep_ms(100);
    }
    return interrupted ? 1 : 0;
}

static void stop_programs(void)
{
    size_t i;
    for (i = 0; i < program_count; i++) {
        Program *program = &programs[i];
        if (!program->launched) continue;
        if (!program->finished) {
#ifdef _WIN32
            if (WaitForSingleObject(program->handle, 0) == WAIT_TIMEOUT) {
                TerminateProcess(program->handle, 1);
            }
            WaitForSingleObject(program->handle, INFINITE);
            CloseHandle(program->handle);
#else
            kill(program->pid, SIGTERM);
            while (waitpid(program->pid, NULL, 0) < 0) {
                if (errno != EINTR) break;
            }
#endif
            program->finished = 1;
        }
    }
}

static int cleanup_shm(void)
{
    int status = 0;
    if (demo._state != NULL && demo.destroy(&demo) != 0) status = -1;
    if (metrics._state != NULL && metrics.destroy(&metrics) != 0) status = -1;
    return status;
}

int main(void)
{
    size_t i;
    int result = EXIT_FAILURE;
    int monitor_result;

    signal(SIGINT, handle_interrupt);
    signal(SIGTERM, handle_interrupt);

    if (load_programs() != 0 || initialize_shm() != 0) goto cleanup;

    for (i = 0; i < program_count; i++) {
        if (launch_program(&programs[i]) != 0) goto cleanup;
    }

    monitor_result = monitor_programs();
    if (monitor_result == 1) {
        printf("\n[MAIN] Interruption detected.\n");
        result = EXIT_SUCCESS;
    } else if (monitor_result == 0) {
        result = EXIT_SUCCESS;
    }

cleanup:
    stop_programs();
    if (cleanup_shm() != 0) result = EXIT_FAILURE;
    return result;
}
