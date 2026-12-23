/*
 * Sleeping Barber Problem with FIFO fairness
 * Uses: POSIX Threads (pthreads) + POSIX semaphores
 *
 * Compile:  gcc -Wall -Wextra sleeping_barber.c -o barber -pthread
 * Run:      ./barber [chairs] [customers] [haircut_ms] [seed]
 *
 * Defaults: chairs=5  customers=12  haircut_ms=200  seed=42
 *
 * Examples:
 *   ./barber                 -> default run
 *   ./barber 3 12 200 42     -> 3 waiting chairs
 *   ./barber 8 20 150 7      -> 8 chairs, 20 customers, 150 ms haircut, seed 7
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <semaphore.h>
#include <time.h>
#include <errno.h>

#define DEF_CHAIRS      5
#define DEF_CUSTOMERS   12
#define DEF_HAIRCUT_MS  200
#define DEF_SEED        42
#define MAX_CUSTOMERS   10000

/* ---------- FIFO waiting queue (circular buffer) ---------- */
typedef struct {
    int    id;        /* customer thread id                        */
    int    arrival;   /* arrival sequence number (1,2,3...)        */
    double arrive_t;  /* time (s) the customer joined the queue    */
} Entry;

/* ---------- Configuration (set once in main, read-only afterwards) ---------- */
static int num_chairs    = DEF_CHAIRS;
static int num_customers = DEF_CUSTOMERS;
static int haircut_ms    = DEF_HAIRCUT_MS;

/* ---------- Shared state (protected by `mutex`) ---------- */
static Entry *queue;
static int head = 0, tail = 0, waiting = 0;
static int arrival_counter = 0;
static int turned_away = 0;
static int max_waiting = 0;      /* longest queue ever seen            */
static int closing = 0;          /* set by main when all customers done */

/* ---------- Synchronization ---------- */
static sem_t customers;          /* counts waiting customers; barber sleeps on it */
static sem_t *cust_ready;        /* per customer: "barber is ready for you"       */
static sem_t *cust_done;         /* per customer: "haircut finished"              */
static pthread_mutex_t mutex     = PTHREAD_MUTEX_INITIALIZER; /* queue + counters */
static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER; /* keeps log lines whole */

/* ---------- Results (written only by the barber thread, read after join) ---------- */
static int    *served_arrival;   /* arrival numbers in order of service */
static int    *served_id;        /* customer ids in order of service    */
static double *served_wait;      /* waiting time (s) of each served one */
static int     served_count = 0;
static double  barber_busy = 0.0;
static double  barber_idle = 0.0;

/* ---------- Fail-fast POSIX error handling ---------- */
static void check_sys(int rc, const char *operation) {
    if (rc == -1) {
        perror(operation);
        exit(EXIT_FAILURE);
    }
}

static void check_thread(int rc, const char *operation) {
    if (rc != 0) {
        fprintf(stderr, "%s: %s\n", operation, strerror(rc));
        exit(EXIT_FAILURE);
    }
}

static void wait_sem(sem_t *sem) {
    int rc;
    do {
        rc = sem_wait(sem);
    } while (rc == -1 && errno == EINTR);
    check_sys(rc, "sem_wait");
}

/* ---------- Time helpers ---------- */
static struct timespec t0;

static double now_s(void) {
    struct timespec t;
    check_sys(clock_gettime(CLOCK_MONOTONIC, &t), "clock_gettime");
    return (t.tv_sec - t0.tv_sec) + (t.tv_nsec - t0.tv_nsec) / 1e9;
}

static void sleep_ms(int ms) {
    struct timespec ts;
    ts.tv_sec  = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    int rc;
    do {
        rc = nanosleep(&ts, &ts);
    } while (rc == -1 && errno == EINTR);
    check_sys(rc, "nanosleep");
}

/* Timestamped, thread-safe logging. Lock order is always mutex -> log_mutex. */
static void log_msg(const char *who, int id, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#include <stdarg.h>
static void log_msg(const char *who, int id, const char *fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);

    check_thread(pthread_mutex_lock(&log_mutex), "pthread_mutex_lock");
    if (id > 0) printf("[%7.3fs] %-8s %2d: %s\n", now_s(), who, id, buf);
    else        printf("[%7.3fs] %-8s   : %s\n", now_s(), who, buf);
    fflush(stdout);
    check_thread(pthread_mutex_unlock(&log_mutex), "pthread_mutex_unlock");
}

/* ---------- Barber thread ---------- */
static void *barber(void *arg) {
    (void)arg;
    while (1) {
        /* Item 1: print "SLEEPING" only if the queue is really empty */
        double sleep_start = -1.0;
        check_thread(pthread_mutex_lock(&mutex), "pthread_mutex_lock");
        if (waiting == 0 && !closing) {
            sleep_start = now_s();
            log_msg("Barber", 0, "no customers -> SLEEPING");
        }
        check_thread(pthread_mutex_unlock(&mutex), "pthread_mutex_unlock");

        wait_sem(&customers);            /* sleep until a customer arrives */

        check_thread(pthread_mutex_lock(&mutex), "pthread_mutex_lock");
        if (waiting == 0) {
            if (closing) {               /* shutdown signal from main */
                check_thread(pthread_mutex_unlock(&mutex), "pthread_mutex_unlock");
                break;
            }
            check_thread(pthread_mutex_unlock(&mutex), "pthread_mutex_unlock");/* spurious wake: should not happen */
            continue;
        }
        Entry e = queue[head];           /* FIFO: take from the front */
        head = (head + 1) % num_chairs;
        waiting--;
        double start = now_s();
        served_arrival[served_count] = e.arrival;
        served_id[served_count]      = e.id;
        served_wait[served_count]    = start - e.arrive_t;
        served_count++;
        check_thread(pthread_mutex_unlock(&mutex), "pthread_mutex_unlock");

        if (sleep_start >= 0.0) {
            barber_idle += start - sleep_start;
            log_msg("Barber", 0, "woken up");
        }

        log_msg("Barber", e.id, "START haircut (arrival #%d, waited %.0f ms)",
                e.arrival, (start - e.arrive_t) * 1000.0);
        check_sys(sem_post(&cust_ready[e.id]), "sem_post");     /* call this customer to the chair */
        sleep_ms(haircut_ms);            /* the haircut */
        barber_busy += now_s() - start;
        log_msg("Barber", e.id, "DONE  haircut");
        check_sys(sem_post(&cust_done[e.id]), "sem_post");      /* tell the customer he can leave */
    }
    log_msg("Barber", 0, "closing shop");
    return NULL;
}

/* ---------- Customer thread ---------- */
typedef struct {
    int id;
    int delay_ms;   /* independent random arrival time, decided in main() */
} CustArg;

static void *customer(void *arg) {
    CustArg *a = (CustArg *)arg;
    int id = a->id;
    sleep_ms(a->delay_ms);               /* arrive at our own random time */

    check_thread(pthread_mutex_lock(&mutex), "pthread_mutex_lock");
    if (waiting < num_chairs) {
        int my_arrival = ++arrival_counter;
        queue[tail].id       = id;
        queue[tail].arrival  = my_arrival;
        queue[tail].arrive_t = now_s();
        tail = (tail + 1) % num_chairs;
        waiting++;
        if (waiting > max_waiting) max_waiting = waiting;
        log_msg("Customer", id, "ARRIVES (arrival #%d), queue position %d/%d",
                my_arrival, waiting, num_chairs);
        check_thread(pthread_mutex_unlock(&mutex), "pthread_mutex_unlock");

        check_sys(sem_post(&customers), "sem_post");            /* wake barber if asleep */
        wait_sem(&cust_ready[id]);       /* wait my turn (FIFO order) */
        wait_sem(&cust_done[id]);        /* wait until my haircut is finished */
        log_msg("Customer", id, "leaves satisfied");
    } else {
        turned_away++;
        log_msg("Customer", id, "shop full -> LEAVES");
        check_thread(pthread_mutex_unlock(&mutex), "pthread_mutex_unlock");
    }
    return NULL;
}

/* ---------- Argument parsing ---------- */
static int parse_int(const char *s, int lo, int hi, const char *name) {
    char *end;
    long v = strtol(s, &end, 10);
    if (*s == '\0' || *end != '\0' || v < lo || v > hi) {
        fprintf(stderr, "Invalid %s '%s' (allowed %d..%d)\n", name, s, lo, hi);
        exit(1);
    }
    return (int)v;
}

int main(int argc, char **argv) {
    unsigned int seed = DEF_SEED;

    if (argc > 5 || (argc > 1 && strcmp(argv[1], "-h") == 0)) {
        fprintf(stderr, "Usage: %s [chairs] [customers] [haircut_ms] [seed]\n", argv[0]);
        return 1;
    }
    if (argc > 1) num_chairs    = parse_int(argv[1], 1, 1000, "chairs");
    if (argc > 2) num_customers = parse_int(argv[2], 1, MAX_CUSTOMERS, "customers");
    if (argc > 3) haircut_ms    = parse_int(argv[3], 1, 10000, "haircut_ms");
    if (argc > 4) seed          = (unsigned int)parse_int(argv[4], 0, 1000000, "seed");

    /* allocate everything that depends on the arguments */
    queue          = calloc(num_chairs, sizeof *queue);
    cust_ready     = calloc(num_customers + 1, sizeof *cust_ready);
    cust_done      = calloc(num_customers + 1, sizeof *cust_done);
    served_arrival = calloc(num_customers, sizeof *served_arrival);
    served_id      = calloc(num_customers, sizeof *served_id);
    served_wait    = calloc(num_customers, sizeof *served_wait);
    pthread_t *cust_t = calloc(num_customers, sizeof *cust_t);
    CustArg   *args   = calloc(num_customers, sizeof *args);
    if (!queue || !cust_ready || !cust_done || !served_arrival || !served_id ||
        !served_wait || !cust_t || !args) {
        fprintf(stderr, "Out of memory\n");
        return 1;
    }

    check_sys(sem_init(&customers, 0, 0), "sem_init");
    for (int i = 0; i <= num_customers; i++) {
        check_sys(sem_init(&cust_ready[i], 0, 0), "sem_init");
        check_sys(sem_init(&cust_done[i], 0, 0), "sem_init");
    }

    /* Items 2 and 3: random numbers are drawn here, in ONE thread, with rand_r.
     * Each customer gets an independent arrival time inside a window, so
     * customer id and arrival order are NOT the same thing.                    */
    int window_ms = num_customers * haircut_ms * 7 / 10;   /* arrivals faster than service */
    if (window_ms < 1) window_ms = 1;
    unsigned int rng = seed;
    for (int i = 0; i < num_customers; i++) {
        args[i].id       = i + 1;
        args[i].delay_ms = (int)(rand_r(&rng) % (unsigned)window_ms);
    }

    printf("=== Sleeping Barber (FIFO) | chairs=%d, customers=%d, haircut=%d ms, seed=%u ===\n\n",
           num_chairs, num_customers, haircut_ms, seed);

    check_sys(clock_gettime(CLOCK_MONOTONIC, &t0), "clock_gettime");

    pthread_t barber_t;
    check_thread(pthread_create(&barber_t, NULL, barber, NULL), "pthread_create");
    for (int i = 0; i < num_customers; i++)
        check_thread(pthread_create(&cust_t[i], NULL, customer, &args[i]), "pthread_create");

    /* Item 4: no guessing with usleep(). A customer thread only ends after
     * its haircut is DONE (or it was turned away), so when every customer is
     * joined the queue is empty and the barber is finished.                    */
    for (int i = 0; i < num_customers; i++) check_thread(pthread_join(cust_t[i], NULL), "pthread_join");

    check_thread(pthread_mutex_lock(&mutex), "pthread_mutex_lock");
    closing = 1;
    check_thread(pthread_mutex_unlock(&mutex), "pthread_mutex_unlock");
    check_sys(sem_post(&customers), "sem_post");                /* shutdown signal */
    check_thread(pthread_join(barber_t, NULL), "pthread_join");
    double total = now_s();

    /* ---------- Metrics (Item 8) ---------- */
    double sum_wait = 0.0, max_wait = 0.0;
    for (int i = 0; i < served_count; i++) {
        sum_wait += served_wait[i];
        if (served_wait[i] > max_wait) max_wait = served_wait[i];
    }
    double avg_wait = served_count ? sum_wait / served_count : 0.0;

    printf("\n=== RESULTS ===\n");
    printf("Customers          : %d\n", num_customers);
    printf("Served             : %d\n", served_count);
    printf("Turned away        : %d\n", turned_away);
    printf("Max queue length   : %d / %d chairs\n", max_waiting, num_chairs);
    printf("Avg waiting time   : %.1f ms\n", avg_wait * 1000.0);
    printf("Max waiting time   : %.1f ms\n", max_wait * 1000.0);
    printf("Barber busy time   : %.3f s\n", barber_busy);
    printf("Barber idle time   : %.3f s\n", barber_idle);
    printf("Barber utilization : %.1f %%\n", total > 0 ? 100.0 * barber_busy / total : 0.0);
    printf("Total run time     : %.3f s\n", total);

    /* ---------- Fairness verification (Items 5 and 6) ---------- */
    printf("\n=== FAIRNESS VERIFICATION ===\n");
    printf("Service order (customer id)    : ");
    for (int i = 0; i < served_count; i++) printf("%d ", served_id[i]);
    printf("\nService order (arrival number) : ");
    for (int i = 0; i < served_count; i++) printf("%d ", served_arrival[i]);
    printf("\n\n");

    int c1 = 1;  /* service order == arrival order, with no gaps or repeats */
    for (int i = 0; i < served_count; i++)
        if (served_arrival[i] != i + 1) c1 = 0;
    int c2 = (served_count == arrival_counter);                    /* everyone who sat was served */
    int c3 = (served_count + turned_away == num_customers);        /* nobody lost                 */
    int c4 = (max_waiting <= num_chairs);                          /* never more than the chairs  */

    printf("Check 1: service order = arrival order 1,2,3,...  : %s\n", c1 ? "PASS" : "FAIL");
    printf("Check 2: every customer who sat down was served   : %s\n", c2 ? "PASS" : "FAIL");
    printf("Check 3: served + turned away = total customers   : %s\n", c3 ? "PASS" : "FAIL");
    printf("Check 4: queue never exceeded the number of chairs: %s\n", c4 ? "PASS" : "FAIL");
    int fair = c1 && c2 && c3 && c4;
    printf("\nResult: %s\n", fair ? "PASS - FIFO order preserved in this run"
                                  : "FAIL - order violated");

    /* One line per run: easy to copy into the report's results table */
    printf("\nSUMMARY,chairs=%d,customers=%d,haircut_ms=%d,seed=%u,served=%d,turned_away=%d,"
           "avg_wait_ms=%.1f,max_wait_ms=%.1f,idle_s=%.3f,fifo=%s\n",
           num_chairs, num_customers, haircut_ms, seed, served_count, turned_away,
           avg_wait * 1000.0, max_wait * 1000.0, barber_idle, fair ? "PASS" : "FAIL");

    /* ---------- Cleanup (Item 4) ---------- */
    check_sys(sem_destroy(&customers), "sem_destroy");
    for (int i = 0; i <= num_customers; i++) {
        check_sys(sem_destroy(&cust_ready[i]), "sem_destroy");
        check_sys(sem_destroy(&cust_done[i]), "sem_destroy");
    }
    check_thread(pthread_mutex_destroy(&mutex), "pthread_mutex_destroy");
    check_thread(pthread_mutex_destroy(&log_mutex), "pthread_mutex_destroy");
    free(queue); free(cust_ready); free(cust_done);
    free(served_arrival); free(served_id); free(served_wait);
    free(cust_t); free(args);

    return fair ? 0 : 2;
}
