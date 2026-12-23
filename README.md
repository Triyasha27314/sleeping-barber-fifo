<div align="center">

# 🧵 Sleeping Barber • FIFO Synchronization

**An operating systems project demonstrating concurrency, bounded waiting queues and fair service using C and POSIX threads.**

![Language](https://img.shields.io/badge/C-POSIX%20Threads-5C6BC0?style=flat-square&logo=c&logoColor=white)
![Platform](https://img.shields.io/badge/Platform-Linux-FCC624?style=flat-square&logo=linux&logoColor=black)
![Synchronization](https://img.shields.io/badge/Synchronization-Mutex%20%26%20Semaphores-9575CD?style=flat-square)
![Tests](https://img.shields.io/badge/Local%20tests-8%20passed-2E7D32?style=flat-square)

</div>

## Overview

The **Sleeping Barber Problem** is a classic operating systems synchronization problem. A single barber serves customers arriving at different times. The barber sleeps when nobody is waiting, wakes when a customer arrives, and serves the waiting customers in first-in, first-out (FIFO) order. A customer leaves without service if all waiting chairs are occupied.

This project implements a configurable, multithreaded simulation with a circular-buffer queue, semaphore-based signalling, race-safe access to shared state, timestamped event logs, and measured waiting and service times.

It was developed as the implemented synchronization prototype of a broader academic operating systems project on Pthread-based parallel processing. Dynamic thread scheduling, load balancing and parallel matrix multiplication were reviewed in the wider study but are **not implemented** in this repository.

## Features

- POSIX Pthreads: one barber thread and a configurable number of customer threads.
- Bounded FIFO circular queue with configurable waiting-chair capacity.
- Mutex-protected queue, counters and thread-safe logging.
- Counting semaphore for waking the barber and per-customer semaphores for service completion.
- Seeded pseudorandom customer arrival delays.
- Graceful shutdown after customer threads finish.
- Real-time event logs and a machine-readable results line.
- Four built-in fairness and accounting checks.

## System architecture

<p align="center">
  <img src="docs/screenshots/architecture.jpg" alt="Original project architecture: customer threads enter a bounded FIFO queue, the barber serves the head, and results are logged and verified" width="900">
</p>

*Architecture diagram from the original project report.*

### Synchronization mechanisms

| Mechanism | Purpose |
|---|---|
| Queue mutex | Protects shared queue state and counters. |
| Logging mutex | Prevents interleaving of log lines. |
| `customers` semaphore | Counts queued customers and wakes the barber. |
| `cust_ready[id]` | Signals that the specific customer has been called. |
| `cust_done[id]` | Signals completion of that customer's haircut. |
| `pthread_join` | Waits for customer completion and barber shutdown. |

The **FIFO guarantee applies to admitted customers in their queue-insertion order**, not thread creation order or customer IDs. Customers who find the shop full are rejected immediately.

## Getting started

### Requirements

- Linux (including Kali Linux, Ubuntu, or Windows Subsystem for Linux)
- GCC with POSIX thread and unnamed semaphore support
- Python 3 for tests; Make is optional

### Compile and run

```bash
git clone https://github.com/Triyasha27314/sleeping-barber-fifo.git
cd sleeping-barber-fifo
gcc -std=c11 -Wall -Wextra -Wpedantic sleeping_barber.c -o barber -pthread
./barber
```

Or use `make` followed by `./barber`.

### Customize the simulation

```bash
./barber [chairs] [customers] [haircut_ms] [seed]

# Reproduce the three configurations from the project report
./barber 3 12 200 42
./barber 5 12 200 42
./barber 8 20 150 7
```

| Parameter | Default | Description |
|---|---:|---|
| `chairs` | 5 | Waiting-chair capacity (1–1000). |
| `customers` | 12 | Number of customer threads (1–10000, subject to OS resources). |
| `haircut_ms` | 200 | Simulated service duration (1–10000 ms). |
| `seed` | 42 | Seed for arrival delays (0–1000000). |

Seeded delays help reproduce a workload, but operating-system scheduling can change the observed order, timings, and admission counts. Start with small customer counts.

## Results

### Original report screenshots

**Three waiting chairs, 12 customers:** one rejected customer; all admitted customers served in FIFO order.

<p align="center">
  <img src="docs/screenshots/report-run-1.jpg" alt="Original Kali Linux terminal results for 3 chairs and 12 customers, all four fairness checks passing" width="820">
</p>

**Eight waiting chairs, 20 customers:** all 20 customers served, with all four fairness checks passing.

<p align="center">
  <img src="docs/screenshots/report-run-3.jpg" alt="Original Kali Linux terminal results for 8 chairs and 20 customers, all four fairness checks passing" width="820">
</p>

### Original report measurements

The following measurements were recorded in the original project report. Each row is an individual simulation run, not a benchmark average.

| Chairs | Customers | Haircut (ms) | Seed | Served | Rejected | Peak queue | Avg. wait (ms) | FIFO |
|---:|---:|---:|---:|---:|---:|---:|---:|:---:|
| 3 | 12 | 200 | 42 | 11 | 1 | 3 | 231.1 | PASS |
| 5 | 12 | 200 | 42 | 12 | 0 | 3 | 266.6 | PASS |
| 8 | 20 | 150 | 7 | 20 | 0 | 7 | 444.9 | PASS |

### Fresh verification runs

The packaged C program was recompiled and executed using the same three argument sets. Full output is included in the repository.

| Configuration | Served | Rejected | Avg. wait (ms) | Max wait (ms) | FIFO |
|---|---:|---:|---:|---:|:---:|
| [3 chairs, 12 customers](docs/example-output/run-1.txt) | 11 | 1 | 228.6 | 575.3 | PASS |
| [5 chairs, 12 customers](docs/example-output/run-2.txt) | 12 | 0 | 269.0 | 625.4 | PASS |
| [8 chairs, 20 customers](docs/example-output/run-3.txt) | 20 | 0 | 433.8 | 1011.9 | PASS |

[Download the fresh results CSV](docs/example-results.csv)

Waiting time is measured from queue admission to dequeue. Barber busy time represents simulated service elapsed time, not CPU utilization; the idle metric measures waits preceding service and excludes the final shutdown wait.

## Fairness verification

Every simulation checks:

1. Service sequence matches the FIFO admission sequence.
2. Every admitted customer receives service.
3. Served customers plus rejected customers equal the total.
4. The queue never exceeds the number of waiting chairs.

The program returns exit code 0 when these checks pass, and 2 when a check fails; invalid arguments and unrecoverable system errors return a nonzero status.

### Automated testing

```bash
python3 -m unittest discover -s tests -v
# or
make test
```

The test suite compiles the C program with strict warnings, then independently validates event logs, service order, single-barber exclusivity, customer completion, queue capacity, summary counters and invalid inputs. It covers single-customer, one-chair, full-capacity, multi-seed and larger concurrent workloads.

**Local test result:** 8 test methods passed (including multiple seed and invalid-input subtests). These checks verify the exercised runs; they do not constitute a formal proof of correctness under every scheduler or resource condition.

## Repository structure

```text
sleeping-barber-fifo/
├── sleeping_barber.c
├── Makefile
├── .gitignore
├── README.md
├── tests/
│   └── test_barber.py
└── docs/
    ├── screenshots/
    │   ├── architecture.jpg
    │   ├── report-run-1.jpg
    │   └── report-run-3.jpg
    ├── example-output/
    │   ├── run-1.txt
    │   ├── run-2.txt
    │   └── run-3.txt
    ├── example-results.csv
    └── legacy-barber-log.txt
```

The legacy log comes from an earlier version of the simulation and is retained as historical documentation. The newer logs come from the packaged implementation. Packaging adds error checking and retry handling for interrupted POSIX waits/sleeps, without replacing the original FIFO design.

## Academic context

Operating Systems • B.Tech Computer Science and Engineering • UPES

The project explores process synchronization concepts through a runnable C implementation, with a focus on mutual exclusion, blocking rather than busy waiting, bounded queues, and FIFO fairness.

---

<div align="center">

**Triyasha Varshney**

[GitHub](https://github.com/Triyasha27314)

</div>
