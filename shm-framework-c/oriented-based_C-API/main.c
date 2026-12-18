/*
 * Gestionnaire central de la démonstration.
 *
 * 1. Lire dans links.txt les programmes à lancer.
 * 2. Créer les espaces de mémoire partagée et leur schéma fixe.
 * 3. Lancer chaque programme dans un processus indépendant.
 * 4. Surveiller les processus jusqu'à leur fin, une erreur ou une interruption.
 * 5. Arrêter les processus restants avant de détruire les SHM.
 *
 * Ce fichier configure les SHM de la démonstration ; leur implémentation et
 * les opérations get/set se trouvent dans shm.h et shm.c.
 */

/* Rend notamment usleep disponible avec les en-têtes de certaines libc. */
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

/*
 * ROOT_DIRECTORY et BIN_DIRECTORY sont fournis par CMake :
 * le premier désigne le dossier de ce projet, le second celui des exécutables.
 * Cela permet de lancer main depuis un autre répertoire de travail.
 *
 * links.txt contient un nom d'exécutable par ligne, sans extension.
 */
#define LINKS_FILE ROOT_DIRECTORY "/links.txt"
#define MAX_PROGRAMS 16
#define PATH_SIZE 512

/* Sous Windows, les exécutables compilés portent l'extension .exe. */
#ifdef _WIN32
#define EXECUTABLE_SUFFIX ".exe"
#else
#define EXECUTABLE_SUFFIX ""
#endif

/*
 * État local d'un processus enfant : launched indique qu'il a été créé ;
 * finished indique que sa terminaison a déjà été constatée et traitée.
 * handle et pid identifient le processus avec l'API du système correspondant.
 */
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

/*
 * Ces variables statiques sont initialisées à zéro : aucun programme n'est
 * enregistré ou lancé, les deux objets SHM sont fermés et interrupted vaut 0.
 * Les objets SHM restent accessibles jusqu'au nettoyage, même après une erreur
 * survenue pendant l'initialisation ou le lancement des programmes.
 */
static Program programs[MAX_PROGRAMS];
static size_t program_count;
static SHM demo = SHM_INITIALIZER;
static SHM metrics = SHM_INITIALIZER;
static volatile sig_atomic_t interrupted;

/*
 * Le gestionnaire de signal ne fait que mémoriser la demande d'arrêt.
 * Les opérations de nettoyage ne sont pas faites ici : elles seront exécutées
 * par le flux normal de main. sig_atomic_t convient à ce partage avec le
 * gestionnaire de signal ; volatile évite d'ignorer une modification extérieure
 * au flux courant.
 */
static void handle_interrupt(int signal_number)
{
    (void)signal_number;
    interrupted = 1;
}

/* Pause entre deux contrôles pour éviter une boucle de surveillance active. */
static void sleep_ms(unsigned int milliseconds)
{
#ifdef _WIN32
    Sleep(milliseconds);
#else
    usleep(milliseconds * 1000);
#endif
}

/*
 * Charger la liste des enfants avant toute création de SHM.
 *
 * Les lignes vides et les commentaires commençant par # sont ignorés après
 * suppression des espaces autour du nom. Chaque nom retenu est associé au
 * dossier des exécutables construit par CMake et à l'extension du système.
 * Le fichier décrit les programmes à lancer ; il ne les compile pas.
 *
 * Retour : 0 si au moins un nom a été chargé, -1 en cas d'erreur détectée.
 */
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

        /* Retirer d'abord les espaces et la fin de ligne, puis les espaces initiaux. */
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

        /*
         * snprintf renvoie la longueur qui aurait été écrite : une longueur
         * supérieure ou égale à la capacité indique un chemin tronqué.
         */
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

/*
 * Définir les schémas ici, côté propriétaire, avant de lancer les clients.
 * Les noms et les types ne peuvent plus changer après SHM_create ; chaque
 * programme doit donc se connecter au bon identifiant et utiliser ces noms.
 *
 * demo et metrics illustrent deux SHM indépendants et de schémas différents.
 * Dans metrics, image réserve une capacité maximale de 1920 x 1080 x 3 octets,
 * soit une image RGB brute ; son contenu initial est vide. Les autres variables
 * sont initialisées avec les valeurs indiquées dans leur schéma.
 */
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

    /*
     * sizeof(tableau) / sizeof(premier élément) calcule le nombre d'entrées
     * sans le recopier à la main. SHM_create remplit l'objet passé par adresse :
     * il devient l'objet propriétaire qui devra appeler destroy.
     */
    printf("[MAIN] Creating SHM 'demo'...\n");
    if (SHM_create(&demo, "demo", demo_schema,
                   sizeof(demo_schema) / sizeof(demo_schema[0])) != 0) {
        return -1;
    }

    /*
     * Si le second SHM échoue, détruire le premier déjà créé. Le nettoyage
     * final vérifie également quels objets sont encore ouverts.
     */
    printf("[MAIN] Creating SHM 'metrics' with a different schema...\n");
    if (SHM_create(&metrics, "metrics", metrics_schema,
                   sizeof(metrics_schema) / sizeof(metrics_schema[0])) != 0) {
        demo.destroy(&demo);
        return -1;
    }
    return 0;
}

/*
 * Lancer un exécutable et conserver de quoi le surveiller et l'arrêter.
 * Retour : 0 si le processus a été créé, -1 si sa création a échoué.
 * Sous POSIX, un échec ultérieur de execl est détecté par la surveillance.
 */
static int launch_program(Program *program)
{
    printf("[MAIN] Launching %s...\n", program->path);
#ifdef _WIN32
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    char command[PATH_SIZE + 2];

    /*
     * CreateProcess reçoit une ligne de commande modifiable ; les guillemets
     * encadrent le chemin pour prendre en charge les espaces. startup.cb
     * indique à Windows la taille de la structure passée.
     */
    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    snprintf(command, sizeof(command), "\"%s\"", program->path);
    if (!CreateProcessA(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL,
                        &startup, &process)) {
        fprintf(stderr, "[MAIN] ERROR: Unable to launch %s\n", program->path);
        return -1;
    }
    /*
     * Le handle du thread initial n'est plus nécessaire. Le handle du processus
     * est conservé jusqu'à la détection de sa fin ou jusqu'à son arrêt.
     */
    CloseHandle(process.hThread);
    program->handle = process.hProcess;
#else
    /*
     * Vider stdout avant fork pour éviter que le parent et l'enfant ne
     * réémettent chacun une copie du texte encore en tampon.
     * fork retourne le PID de l'enfant au parent, 0 à l'enfant, ou -1.
     */
    fflush(stdout);
    program->pid = fork();
    if (program->pid < 0) {
        fprintf(stderr, "[MAIN] ERROR: Unable to launch %s\n", program->path);
        return -1;
    }
    if (program->pid == 0) {
        /*
         * Dans l'enfant, remplacer le programme courant par l'exécutable
         * demandé. Le premier argument après le chemin devient son argv[0].
         * Si execl revient, il a échoué : _exit évite notamment de vider
         * les tampons hérités du parent et signale l'échec par le code 127.
         */
        execl(program->path, program->path, (char *)NULL);
        perror("[MAIN] Unable to execute child process");
        _exit(127);
    }
#endif
    /* Marquer uniquement les processus effectivement créés pour le nettoyage. */
    program->launched = 1;
    return 0;
}

/*
 * Surveiller tous les enfants sans bloquer sur un seul :
 * - 0 : tous se sont terminés avec succès ;
 * - -1 : un enfant a échoué ou une attente POSIX a échoué ;
 * - 1 : une interruption a été demandée.
 *
 * Contrairement à un arrêt dès la première fin normale, on attend ici que
 * tous les programmes réussissent. En cas d'erreur ou d'interruption,
 * main passe au nettoyage, qui arrête les enfants éventuellement restants.
 */
static int monitor_programs(void)
{
    size_t remaining = program_count;

    printf("\n[MAIN] All programs are running. Press CTRL+C to stop.\n\n");
    while (remaining > 0 && !interrupted) {
        size_t i;
        for (i = 0; i < program_count; i++) {
            Program *program = &programs[i];
            /* Un enfant déjà traité ne doit pas être attendu une seconde fois. */
            if (!program->launched || program->finished) continue;
#ifdef _WIN32
            /*
             * Un délai nul vérifie l'état sans attendre. Une fois terminé,
             * lire le code de sortie et fermer le handle conservé au lancement.
             */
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
                /*
                 * WNOHANG rend immédiatement la main si l'enfant tourne
                 * encore. Un PID retourné signifie que sa fin a été recueillie ;
                 * on vérifie alors qu'il a quitté normalement avec le code 0.
                 */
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
                    /* Un signal peut interrompre waitpid : reprendre la boucle. */
                    if (errno == EINTR) continue;
                    perror("[MAIN] waitpid");
                    return -1;
                }
            }
#endif
        }
        /* Une courte pause limite l'utilisation du processeur entre contrôles. */
        if (remaining > 0) sleep_ms(100);
    }
    return interrupted ? 1 : 0;
}

/*
 * Nettoyer les enfants lancés mais pas encore traités. Cette fonction est aussi
 * utilisée si le lancement n'a réussi que pour une partie de la liste.
 *
 * Windows : terminer si nécessaire, attendre, puis fermer le handle.
 * POSIX : envoyer SIGTERM puis recueillir la fin avec waitpid ; si l'attente
 * est interrompue par un signal, elle est réessayée. Il n'y a pas de délai
 * maximal ni de terminaison forcée après SIGTERM dans cette implémentation.
 */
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

/*
 * Détruire les SHM encore ouverts par ce propriétaire. _state vaut NULL pour
 * un objet jamais créé ou déjà fermé/détruit : cela permet d'utiliser le même
 * nettoyage après succès ou après une initialisation partielle.
 *
 * Cette fonction est appelée après stop_programs, car les clients ne doivent
 * plus utiliser les segments lorsque le propriétaire les détruit.
 */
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

    /*
     * Une interruption demande un passage par le nettoyage plutôt qu'une sortie
     * immédiate. result commence en échec et ne devient un succès qu'après une
     * fin normale de la surveillance ou une interruption traitée.
     */
    signal(SIGINT, handle_interrupt);
    signal(SIGTERM, handle_interrupt);

    /* Ne démarrer les enfants qu'une fois leurs SHM créés. */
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
    /*
     * Point de sortie commun : arrêter et attendre les enfants avant de détruire
     * les SHM. Un échec de destruction rend le résultat final non nul, même si
     * la surveillance s'était bien terminée.
     */
    stop_programs();
    if (cleanup_shm() != 0) result = EXIT_FAILURE;
    return result;
}
