#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <stdint.h>
#include <unistd.h>
#include <time.h>

#define NUMBER_OF_ACCOUNTS 8
#define INITIAL_BALANCE 100
#define NUMBER_OF_THREADS 4
#define TRANSFERS_PER_THREAD 2000
#define MAX_LOCKS_PER_TX 16

typedef struct {
    int locked_ids[MAX_LOCKS_PER_TX];
    int locked_count;
} Tx;

static int accounts[NUMBER_OF_ACCOUNTS];
static pthread_mutex_t record_lock[NUMBER_OF_ACCOUNTS];
static pthread_mutex_t print_lock = PTHREAD_MUTEX_INITIALIZER;

/* Random integer in [a,b] */
static int ran(int a, int b) {
    return a + rand() % (b - a + 1);
}

/* Begin transaction */
static void tx_begin(Tx *transaction) {
    transaction->locked_count = 0;
}

/* Check if already locked in this transaction */
static int tx_is_locked(Tx *tx, int id) {
    for (int i = 0; i < tx->locked_count; ++i)
        if (tx->locked_ids[i] == id) return 1;
    return 0;
}

/* Lock a record (account) and record it in tx.
   Caller should ensure locks are requested in non-decreasing order
   to avoid deadlocks (we enforce ordering in transfer). */
static void tx_lock_record(Tx *transaction, int id) {
    if (tx_is_locked(transaction, id)) return;
    pthread_mutex_lock(&record_lock[id]);
    if (transaction->locked_count < MAX_LOCKS_PER_TX) {
        transaction->locked_ids[transaction->locked_count++] = id;
    } else {
        // should not happen in this demo
        pthread_mutex_unlock(&record_lock[id]);
        fprintf(stderr, "Too many locks in transaction\n");
        exit(1);
    }
}

/* Commit: release all locks */
static void tx_commit(Tx *transaction) {
    // release in reverse order (not strictly required here)
    for (int i = transaction->locked_count - 1; i >= 0; --i) {
        int id = transaction->locked_ids[i];
        pthread_mutex_unlock(&record_lock[id]);
    }
    transaction->locked_count = 0;
}

/* Perform a transfer inside a transaction */
static void tx_transfer(Tx *transaction, int from, int to, int amount, int t_id) {
    if (from == to) return;

    int a = from, b = to;
    if (a > b) { int tmp = a; a = b; b = tmp; }

    /* Growing phase: acquire locks in a fixed global order (a then b) */
    tx_lock_record(transaction, a);
    tx_lock_record(transaction, b);

    /* Now both accounts locked; do transfer logic */
    if (accounts[from] >= amount) {
        accounts[from] -= amount;
        accounts[to] += amount;

        pthread_mutex_lock(&print_lock);
        printf("[T %d] transferred %d from %d -> %d\n", t_id, amount, from, to);
        pthread_mutex_unlock(&print_lock);
    } else {
        pthread_mutex_lock(&print_lock);
        // insufficient funds
        //printf("[T %d] insufficient funds for %d -> %d (need %d, have %d)\n", t_id, from, to, amount, accounts[from]);
        pthread_mutex_unlock(&print_lock);
    }

    /* Shrinking phase: commit (release locks) */
    tx_commit(transaction);
}

/* Worker thread: does many random transfers */
static void *worker(void *arg) {
    int t_id = *(int *)arg;
    free(arg);

    /* seed RNG per thread */
    unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)pthread_self();
    srand(seed);

    Tx tx;
    for (int i = 0; i < TRANSFERS_PER_THREAD; ++i) {
        tx_begin(&tx);
        int from = ran(0, NUMBER_OF_ACCOUNTS - 1);
        int to;
        do {
            to = ran(0, NUMBER_OF_ACCOUNTS - 1);
        } while (to == from);

        int amount = ran(1, 20); /* small random amount */
        tx_transfer(&tx, from, to, amount, t_id);
        /* small delay */
        if ((i & 7) == 0) usleep(100);
    }

    return NULL;
}

int main(void) {
    /* init accounts and locks */
    for (int i = 0; i < NUMBER_OF_ACCOUNTS; ++i) {
        accounts[i] = INITIAL_BALANCE;
        if (pthread_mutex_init(&record_lock[i], NULL) != 0) {
            perror("pthread_mutex_init");
            return 1;
        }
    }

    pthread_t threads[NUMBER_OF_THREADS];

    for (int i = 0; i < NUMBER_OF_THREADS; ++i) {
        int *tid = malloc(sizeof(int));
        if (!tid) { perror("malloc"); exit(1); }
        *tid = i + 1;
        if (pthread_create(&threads[i], NULL, worker, tid) != 0) {
            perror("pthread_create");
            return 1;
        }
    }

    for (int i = 0; i < NUMBER_OF_THREADS; ++i) {
        pthread_join(threads[i], NULL);
    }

    /* print final balances and total */
    int total = 0;
    printf("\nFinal balances:\n");
    for (int i = 0; i < NUMBER_OF_ACCOUNTS; ++i) {
        printf("Account %d: %d\n", i, accounts[i]);
        total += accounts[i];
    }
    printf("Total balance: %d (expected %d)\n", total, NUMBER_OF_ACCOUNTS * INITIAL_BALANCE);

    /* destroy locks */
    for (int i = 0; i < NUMBER_OF_ACCOUNTS; ++i)
        pthread_mutex_destroy(&record_lock[i]);

    return 0;
}
