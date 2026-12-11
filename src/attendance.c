/*
 * Process 1 - "Attendance" ("Atendimento")
 *
 * Usage: ./attendance N X
 *   N: number of customers to create (0 = infinite; stop by pressing 's')
 *   X: patience (ms) of low-priority customers; high priority gets X/2
 *
 * User-level threads (context switching + our own scheduler, see uthread.c):
 *   - Reception: creates the semaphores, spawns Client processes, reads the
 *                demand file and enqueues customers with a random priority.
 *   - Attendant: dequeues customers, wakes them, waits for their service,
 *                records their PID in the LNG, computes satisfaction and wakes
 *                the Analyst.
 *   - Keyboard : (N = 0 only) watches for the 's' key to stop.
 *
 * No thread makes blocking calls: every wait polls and then yields.
 */
#define _GNU_SOURCE
#include "analyst_handle.h"
#include "cooperative_wait.h"
#include "customer_queue.h"
#include "lng_file.h"
#include "shared_names.h"
#include "stopwatch.h"
#include "uthread.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <semaphore.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define EXIT_USAGE_ERROR       2
#define EXEC_FAILURE_EXIT_CODE 127
#define INFINITE_CUSTOMERS     0
#define SEMAPHORE_PERMISSIONS  0644
#define STOP_KEY_LOWER         's'
#define STOP_KEY_UPPER         'S'

typedef struct {
    long created;
    long served;
    long satisfied;
    long discarded; /* still waiting in the queue when the program stopped */
} statistics_t;

typedef struct {
    long             customer_target; /* N */
    long             patience_ms;     /* X */
    char             client_path[PATH_MAX];
    char             analyst_path[PATH_MAX];

    customer_queue_t queue;
    sem_t           *service_semaphore;
    sem_t           *lng_lock;
    analyst_handle_t analyst;
    long             unprinted_pids; /* PIDs in the LNG not printed yet */

    bool             semaphores_ready;
    bool             reception_finished;
    bool             attendant_finished;
    bool             fatal_error;

    statistics_t     stats;
} attendance_t;

/* Set by the 's' key or by SIGINT/SIGTERM. */
static volatile sig_atomic_t stop_requested = 0;

static struct termios original_terminal;
static bool           terminal_modified = false;

/* ------------------------------------------------------------------ */
/* Setup helpers                                                        */
/* ------------------------------------------------------------------ */

static void handle_stop_signal(int signal_number)
{
    (void)signal_number;
    stop_requested = 1;
}

static void install_signal_handlers(void)
{
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = handle_stop_signal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
}

static bool parse_non_negative(const char *text, long *out)
{
    char *end;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || value < 0)
        return false;
    *out = value;
    return true;
}

static void print_usage(const char *program)
{
    fprintf(stderr,
            "Uso: %s N X\n"
            "  N: número de clientes (0 = infinitos; pressione 's' para encerrar)\n"
            "  X: paciência em ms da prioridade baixa (prioridade alta = X/2)\n",
            program);
}

static bool build_sibling_path(char *out, size_t size, const char *directory, const char *name)
{
    int written = snprintf(out, size, "%s/%s", directory, name);
    return written > 0 && (size_t)written < size;
}

/* Client and Analyst executables live next to this program's executable. */
static bool resolve_executable_paths(attendance_t *app)
{
    char directory[PATH_MAX];
    ssize_t length = readlink("/proc/self/exe", directory, sizeof directory - 1);
    if (length < 0)
        return false;
    directory[length] = '\0';

    char *last_slash = strrchr(directory, '/');
    if (last_slash == NULL)
        return false;
    *last_slash = '\0';

    return build_sibling_path(app->client_path, sizeof app->client_path, directory, "client") &&
           build_sibling_path(app->analyst_path, sizeof app->analyst_path, directory, "analyst");
}

static void restore_terminal(void)
{
    if (!terminal_modified)
        return;
    tcsetattr(STDIN_FILENO, TCSANOW, &original_terminal);
    terminal_modified = false;
}

/* Lets single key presses be read without waiting for Enter. */
static void enable_raw_keyboard(void)
{
    if (!isatty(STDIN_FILENO) || tcgetattr(STDIN_FILENO, &original_terminal) != 0)
        return;
    struct termios raw = original_terminal;
    raw.c_lflag &= ~(ICANON | ECHO);
    raw.c_cc[VMIN]  = 0;
    raw.c_cc[VTIME] = 0;
    terminal_modified = tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0;
}

static void request_fatal_stop(attendance_t *app, const char *message)
{
    fprintf(stderr, "%s\n", message);
    app->fatal_error = true;
    stop_requested   = 1;
}

/* ------------------------------------------------------------------ */
/* Semaphores                                                           */
/* ------------------------------------------------------------------ */

static sem_t *create_fresh_semaphore(const char *name)
{
    sem_unlink(name); /* leftover from an interrupted previous run */
    return sem_open(name, O_CREAT | O_EXCL, SEMAPHORE_PERMISSIONS, 1);
}

static bool create_semaphores(attendance_t *app)
{
    app->service_semaphore = create_fresh_semaphore(SERVICE_SEMAPHORE_NAME);
    app->lng_lock          = create_fresh_semaphore(LNG_LOCK_SEMAPHORE_NAME);
    return app->service_semaphore != SEM_FAILED && app->lng_lock != SEM_FAILED;
}

static void destroy_semaphores(attendance_t *app)
{
    if (app->service_semaphore != SEM_FAILED)
        sem_close(app->service_semaphore);
    if (app->lng_lock != SEM_FAILED)
        sem_close(app->lng_lock);
    sem_unlink(SERVICE_SEMAPHORE_NAME);
    sem_unlink(LNG_LOCK_SEMAPHORE_NAME);
}

/* ------------------------------------------------------------------ */
/* Thread 2 - Reception                                                 */
/* ------------------------------------------------------------------ */

static void kill_and_reap(pid_t pid)
{
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
}

static bool should_create_more(const attendance_t *app)
{
    if (stop_requested)
        return false;
    return app->customer_target == INFINITE_CUSTOMERS ||
           app->stats.created < app->customer_target;
}

static int read_demand(void)
{
    FILE *file = fopen(DEMAND_FILE, "r");
    if (file == NULL)
        return -1;
    int service_time = -1;
    if (fscanf(file, "%d", &service_time) != 1)
        service_time = -1;
    fclose(file);
    unlink(DEMAND_FILE); /* "once read, it may be deleted" */
    return service_time;
}

static priority_t random_priority(void)
{
    return (rand() % 2 == 0) ? PRIORITY_HIGH : PRIORITY_LOW; /* 50% each */
}

static double patience_for(const attendance_t *app, priority_t priority)
{
    return priority == PRIORITY_HIGH ? (double)app->patience_ms / 2.0
                                     : (double)app->patience_ms;
}

/* Forks a Client and waits (cooperatively) until it suspends itself after
 * writing the demand file. Returns its PID, or -1 on failure.
 *
 * Performance: vfork() instead of fork(). The child only calls exec, so
 * copying the parent's page tables (fork) is wasted work; with vfork the
 * child borrows the parent's memory until exec. The parent is suspended only
 * until the exec happens. After vfork the child may only call exec or _exit
 * (and async-signal-safe functions such as write), so no perror()/stdio. */
static pid_t spawn_suspended_client(attendance_t *app)
{
    pid_t pid;
    while ((pid = vfork()) < 0) {
        if (errno != EAGAIN)
            return -1;
        uthread_yield_idle(); /* process table momentarily full */
    }

    if (pid == 0) {
        static const char message[] = "exec do cliente falhou\n";
        execl(app->client_path, "client", (char *)NULL);
        write(STDERR_FILENO, message, sizeof message - 1);
        _exit(EXEC_FAILURE_EXIT_CODE);
    }

    int status;
    pid_t result = cooperative_waitpid(pid, &status, WUNTRACED);
    if (result == pid && WIFSTOPPED(status))
        return pid;
    if (result == -1)
        kill_and_reap(pid);
    return -1;
}

static bool enqueue_customer(attendance_t *app, pid_t pid, double arrival_ms, int service_time)
{
    customer_t customer;
    customer.pid          = pid;
    customer.arrival_ms   = arrival_ms;
    customer.priority     = random_priority();
    customer.service_time = service_time;
    customer.patience_ms  = patience_for(app, customer.priority);
    return queue_push(&app->queue, &customer) == 0;
}

/* Creates one customer. Returns false when reception must stop. */
static bool receive_one_customer(attendance_t *app)
{
    double arrival_ms = stopwatch_elapsed_ms();
    pid_t pid = spawn_suspended_client(app);
    if (pid < 0) {
        request_fatal_stop(app, "falha ao criar um processo cliente");
        return false;
    }

    if (stop_requested) { /* stop requested while the client was starting */
        kill_and_reap(pid);
        unlink(DEMAND_FILE);
        return false;
    }

    int service_time = read_demand();
    if (service_time < 0) {
        kill_and_reap(pid);
        request_fatal_stop(app, "falha ao ler o arquivo de demanda do cliente");
        return false;
    }

    if (!enqueue_customer(app, pid, arrival_ms, service_time)) {
        kill_and_reap(pid);
        request_fatal_stop(app, "memória insuficiente para a fila de clientes");
        return false;
    }

    app->stats.created++;
    return true;
}

static void reception_thread(void *arg)
{
    attendance_t *app = arg;

    if (!create_semaphores(app)) {
        perror("sem_open");
        request_fatal_stop(app, "falha ao criar os semáforos");
        app->reception_finished = true;
        return;
    }
    app->semaphores_ready = true;

    while (should_create_more(app)) {
        if (queue_size(&app->queue) >= MAX_WAITING_CUSTOMERS) {
            uthread_yield_idle(); /* queue full: pause creation */
            continue;
        }
        if (!receive_one_customer(app))
            break;
        uthread_yield();
    }

    app->reception_finished = true;
}

/* ------------------------------------------------------------------ */
/* Thread 1 - Attendant                                                 */
/* ------------------------------------------------------------------ */

static void record_served_pid(attendance_t *app, pid_t pid)
{
    cooperative_sem_wait(app->lng_lock);
    if (lng_append(LNG_FILE, (long)pid) == 0)
        app->unprinted_pids++;
    else
        perror("escrita em " LNG_FILE);
    sem_post(app->lng_lock);
}

static void wait_service_semaphore_open(attendance_t *app)
{
    cooperative_sem_wait(app->service_semaphore);
    sem_post(app->service_semaphore);
}

static void serve(attendance_t *app, const customer_t *customer)
{
    kill(customer->pid, SIGCONT); /* wake the customer up */

    /* The client takes /sem_atend, sleeps its service time, releases the
     * semaphore and exits; its exit marks the end of the service. */
    int status;
    cooperative_waitpid(customer->pid, &status, 0);
    double finished_ms = stopwatch_elapsed_ms();

    wait_service_semaphore_open(app);
    record_served_pid(app, customer->pid);

    app->stats.served++;
    if (customer_is_satisfied(customer, finished_ms))
        app->stats.satisfied++;
}

static long take_batch(long pending)
{
    return pending < ANALYST_BATCH_SIZE ? pending : ANALYST_BATCH_SIZE;
}

/* Wake-up strategy: whenever a full batch of PIDs is waiting. */
static void wake_analyst_if_batch_ready(attendance_t *app)
{
    analyst_refresh_state(&app->analyst);
    if (app->unprinted_pids < ANALYST_BATCH_SIZE)
        return;
    if (analyst_wake(&app->analyst))
        app->unprinted_pids -= ANALYST_BATCH_SIZE;
}

static long count_lng_entries(attendance_t *app)
{
    cooperative_sem_wait(app->lng_lock);
    long count = lng_count(LNG_FILE);
    sem_post(app->lng_lock);
    return count;
}

/* Wakes the Analyst as many times as needed to empty the LNG. */
static void drain_lng(attendance_t *app)
{
    for (;;) {
        analyst_refresh_state(&app->analyst);
        if (app->analyst.pid <= 0)
            return;
        if (!app->analyst.asleep) {
            uthread_yield_idle();
            continue;
        }

        app->unprinted_pids = count_lng_entries(app);
        if (app->unprinted_pids <= 0)
            return;
        if (analyst_wake(&app->analyst))
            app->unprinted_pids -= take_batch(app->unprinted_pids);
    }
}

static void serve_until_done(attendance_t *app)
{
    while (!stop_requested) {
        wake_analyst_if_batch_ready(app);

        customer_t customer;
        if (queue_pop_next(&app->queue, stopwatch_elapsed_ms(), &customer) == 0) {
            serve(app, &customer);
            uthread_yield();
        } else if (app->reception_finished) {
            break;
        } else {
            uthread_yield_idle();
        }
    }
}

static void attendant_thread(void *arg)
{
    attendance_t *app = arg;

    while (!app->semaphores_ready && !app->reception_finished)
        uthread_yield_idle();

    if (app->semaphores_ready) {
        serve_until_done(app);
        drain_lng(app);
    }
    app->attendant_finished = true;
}

/* ------------------------------------------------------------------ */
/* Thread 3 - Keyboard (N = 0 only)                                     */
/* ------------------------------------------------------------------ */

static bool stdin_has_data(void)
{
    fd_set descriptors;
    FD_ZERO(&descriptors);
    FD_SET(STDIN_FILENO, &descriptors);
    struct timeval no_wait = { 0, 0 };
    return select(STDIN_FILENO + 1, &descriptors, NULL, NULL, &no_wait) > 0;
}

static void keyboard_thread(void *arg)
{
    attendance_t *app = arg;
    enable_raw_keyboard();

    while (!stop_requested && !app->attendant_finished) {
        if (stdin_has_data()) {
            char key;
            ssize_t bytes = read(STDIN_FILENO, &key, 1);
            if (bytes == 1 && (key == STOP_KEY_LOWER || key == STOP_KEY_UPPER)) {
                stop_requested = 1;
                break;
            }
            if (bytes == 0) {
                fprintf(stderr, "entrada padrão encerrada; use Ctrl+C para parar\n");
                break;
            }
        }
        uthread_yield_idle();
    }

    restore_terminal();
}

/* ------------------------------------------------------------------ */
/* Lifecycle                                                            */
/* ------------------------------------------------------------------ */

static bool initialize(attendance_t *app, long customer_target, long patience_ms)
{
    memset(app, 0, sizeof *app);
    app->customer_target   = customer_target;
    app->patience_ms       = patience_ms;
    app->service_semaphore = SEM_FAILED;
    app->lng_lock          = SEM_FAILED;
    app->analyst.pid       = -1;
    queue_init(&app->queue);

    if (!resolve_executable_paths(app)) {
        fprintf(stderr, "não foi possível localizar os executáveis client/analyst\n");
        return false;
    }
    if (lng_reset(LNG_FILE) != 0) {
        perror("criação de " LNG_FILE);
        return false;
    }
    unlink(DEMAND_FILE);
    return analyst_spawn(&app->analyst, app->analyst_path) == 0;
}

static bool start_threads(attendance_t *app)
{
    if (uthread_create(reception_thread, app) < 0 || uthread_create(attendant_thread, app) < 0)
        return false;
    if (app->customer_target == INFINITE_CUSTOMERS && uthread_create(keyboard_thread, app) < 0)
        return false;
    return true;
}

static void discard_waiting_customers(attendance_t *app)
{
    customer_t customer;
    while (queue_pop_front(&app->queue, &customer) == 0) {
        kill_and_reap(customer.pid);
        app->stats.discarded++;
    }
}

static void shut_down(attendance_t *app)
{
    discard_waiting_customers(app);
    analyst_terminate(&app->analyst);
    destroy_semaphores(app);
    queue_destroy(&app->queue);
    unlink(ANALYST_PID_FILE);
    unlink(DEMAND_FILE);
    if (!app->fatal_error)
        unlink(LNG_FILE);
}

static void print_report(const attendance_t *app, double total_ms)
{
    const statistics_t *stats = &app->stats;
    double rate = stats->served > 0 ? (double)stats->satisfied / (double)stats->served : 0.0;

    printf("===== Relatório do Atendimento =====\n");
    printf("N (clientes pedidos):    %ld%s\n", app->customer_target,
           app->customer_target == INFINITE_CUSTOMERS ? " (infinito)" : "");
    printf("X (paciência, ms):       %ld\n", app->patience_ms);
    printf("Clientes criados:        %ld\n", stats->created);
    printf("Clientes atendidos:      %ld\n", stats->served);
    printf("Clientes satisfeitos:    %ld\n", stats->satisfied);
    printf("Clientes não atendidos:  %ld\n", stats->discarded);
    printf("Despertares do Analista: %ld\n", app->analyst.wake_ups);
    printf("Taxa de satisfação:      %.6f (%.2f%%)\n", rate, rate * 100.0);
    printf("Tempo total de execução: %.3f ms\n", total_ms);
    fflush(stdout);
}

int main(int argc, char **argv)
{
    stopwatch_start();

    long customer_target, patience_ms;
    if (argc != 3 || !parse_non_negative(argv[1], &customer_target) ||
        !parse_non_negative(argv[2], &patience_ms)) {
        print_usage(argv[0]);
        return EXIT_USAGE_ERROR;
    }

    /* Performance: the kernel may delay timers (usleep) by up to the "timer
     * slack" (50 us by default) to group wake-ups. The slack is inherited by
     * the Client processes, whose usleep() asks for only 1-15 us, so the
     * default slack would make every service several times longer than its
     * demand. 1 ns = timers fire as close as possible to the requested time. */
    prctl(PR_SET_TIMERSLACK, 1UL, 0, 0, 0);
    install_signal_handlers();
    atexit(restore_terminal);
    srand((unsigned)time(NULL) ^ (unsigned)getpid());

    static attendance_t app;
    if (!initialize(&app, customer_target, patience_ms)) {
        shut_down(&app);
        return EXIT_FAILURE;
    }

    if (customer_target == INFINITE_CUSTOMERS) {
        printf("Modo infinito: pressione 's' para encerrar.\n");
        fflush(stdout);
    }

    if (!start_threads(&app)) {
        fprintf(stderr, "falha ao criar as threads\n");
        shut_down(&app);
        return EXIT_FAILURE;
    }

    uthread_run();
    shut_down(&app);

    print_report(&app, stopwatch_elapsed_ms());
    return app.fatal_error ? EXIT_FAILURE : EXIT_SUCCESS;
}
