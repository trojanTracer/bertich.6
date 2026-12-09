# Operating Systems – Project 6: Virtual Memory Management and LRU Page Replacement

## Project Information

| Attribute | Details |
|---|---|
| Author | Nicklaus Bertich |
| Date | November 18, 2026 |
| Course | CMP SCI 4760 – Operating Systems |
| Development Environment | CLion |
| Target Environment | Linux |
| Programming Language | C++ |
| Build System | Makefile |
| Version Control | Git |

## Project Overview

This project extends the operating system simulator developed in previous projects by implementing virtual memory management through paging and the Least Recently Used (LRU) page replacement algorithm.

The operating system simulator (`oss`) manages a centralized physical memory frame table while maintaining individual page tables for each child process. Child processes generate randomized memory read and write requests, which OSS evaluates to determine whether the requested pages are resident in physical memory.

Page faults introduce simulated disk I/O delays, temporarily blocking processes until their memory requests can be serviced. When physical memory is fully occupied, OSS uses reference timestamps to select the least recently used frame for replacement.

## Project Purpose

The purpose of this project is to demonstrate virtual memory management within an operating system through the implementation of paging, page replacement, and simulated memory access operations.

Building upon the process management and interprocess communication mechanisms established in previous projects, this implementation introduces logical address translation, page fault handling, dirty bit tracking, simulated disk I/O, and memory reclamation.

Detailed system logging and performance statistics provide insight into memory access behavior, page fault frequency, and page replacement operations.

## Key Features

- Virtual memory management through paging.
- Least Recently Used (LRU) page replacement.
- Individual process page tables and centralized frame management.
- Randomized memory read and write requests.
- Page hit and page fault handling.
- Dirty bit tracking and simulated write-back delays.
- Timestamp-based process blocking and unblocking.
- Memory reclamation following process termination.
- System V shared memory and message queues.
- Configurable logging and verbose output.
- Memory management performance statistics.
- Signal-based termination and IPC resource cleanup.

## System Architecture

The project consists of two primary executables.

### OSS – Operating System Simulator

The `oss` executable acts as the central process and memory manager.

Its responsibilities include:

- Creating and managing child processes.
- Maintaining the simulated system clock.
- Managing process page tables and physical memory frames.
- Receiving and processing memory access requests.
- Handling page faults and selecting replacement frames.
- Managing ready and blocked processes.
- Reclaiming memory upon process termination.
- Recording system activity and performance statistics.

### User – Child Process

The `user` executable represents an individual process operating within the simulated memory environment.

Each child process:

- Attaches to the shared system clock.
- Determines a randomized execution lifetime.
- Waits for dispatch messages from OSS.
- Generates randomized logical memory addresses.
- Generates approximately 70% read and 30% write operations.
- Communicates memory requests through the message queue.
- Notifies OSS when its execution lifetime has expired.

All memory allocation and page replacement decisions are centrally managed by OSS.

## Memory Configuration

| Attribute | Configuration |
|---|---:|
| Physical Memory | 64,000 bytes |
| Logical Memory per Process | 32,000 bytes |
| Page Size | 1,000 bytes |
| Physical Memory Frames | 64 |
| Logical Pages per Process | 32 |
| Logical Address Range | 0–31,999 |
| Process Table Capacity | 20 entries |
| Maximum Concurrent Processes | 18 |

### Process Control Blocks

Each Process Control Block (PCB) maintains the following information:

- Process identifier and occupancy status.
- Simulated process creation time.
- Event completion timestamp.
- Blocked state.
- Individual 32-entry page table.

Page table entries are initialized to `-1`, indicating that the corresponding pages are not resident in physical memory.

### Frame Table

The centralized frame table contains 64 entries.

Each frame maintains the following information:

| Field | Description |
|---|---|
| `occupied` | Indicates whether the frame is allocated |
| `pid` | Identifies the process occupying the frame |
| `page` | Identifies the logical page stored in the frame |
| `dirtyBit` | Indicates whether the page has been modified |
| `LRUs` | Seconds component of the last reference timestamp |
| `LRUn` | Nanoseconds component of the last reference timestamp |

## Memory Management

### Logical Address Translation

Child processes generate randomized logical addresses between 0 and 31,999.

OSS determines the corresponding logical page using:

```cpp
pageNumber = static_cast<int>(floor(rcvbuf.intData / 1000));
```

The process page table is then examined to determine whether the requested page is resident in physical memory.

### Page Hits

When a requested page is resident in physical memory, `pageHit()`:

1. Updates the frame's reference timestamp.
2. Sets the dirty bit if the request is a write operation.
3. Returns the process to the ready queue.
4. Increments the page hit counter.

### Page Faults

When a requested page is not resident in physical memory, `pageMiss()` searches the frame table for an available frame.

If an available frame exists, OSS assigns it to the requested page. Otherwise, OSS invokes `frameReplacement()` to select a replacement frame.

The requesting process is temporarily blocked to simulate the time required for secondary storage operations.

### Least Recently Used (LRU)

The `frameReplacement()` function iterates through the physical memory frame table and compares the reference timestamps of each frame.

The frame containing the oldest reference timestamp is selected for replacement.

Reference timestamps are updated during memory accesses, allowing replacement decisions to account for recent page usage rather than the order in which pages were originally allocated.

### Dirty Bit Management

Dirty bits identify pages that have been modified by memory write operations.

When a dirty frame is selected for replacement, additional simulated time is required to account for writing the existing page to secondary storage before loading the requested page.

| Operation | Simulated Delay |
|---|---:|
| Loading a page into an available frame | 14 ms |
| Replacing a clean page | 14 ms |
| Replacing a dirty page | 28 ms |

These operations simulate memory management behavior without performing actual disk reads or writes.

## Process Management

OSS maintains a ready queue using `std::deque` and a fixed-size array identifying blocked processes.

When a page fault occurs, `blockProcess()` updates the corresponding PCB with an event completion timestamp.

The `unblockProcess()` function periodically compares blocked process timestamps against the simulated system clock. Once the required delay has elapsed, the process is returned to the ready queue.

When a process terminates, `deleteEntry()` uses `waitpid()` to wait for the child process to exit, releases its PCB entry, and reclaims its allocated physical memory frames.

## Interprocess Communication

The simulator utilizes System V shared memory and message queues to coordinate process execution.

Shared memory maintains a centralized simulated system clock consisting of seconds and nanoseconds. OSS advances the clock in 10 ms increments.

Message queues facilitate communication between OSS and its child processes.

| System Call | Purpose |
|---|---|
| `fork()` | Creates child processes |
| `execlp()` | Executes the child process program |
| `waitpid()` | Waits for process termination |
| `shmget()` | Creates or accesses shared memory |
| `shmat()` | Attaches to shared memory |
| `shmdt()` | Detaches from shared memory |
| `shmctl()` | Removes shared memory |
| `msgget()` | Creates or accesses a message queue |
| `msgsnd()` | Sends messages |
| `msgrcv()` | Receives messages |
| `msgctl()` | Removes the message queue |

## Logging and Statistics

OSS records memory requests, page faults, frame allocations, page replacement operations, and process activity.

The process table, ready queue, blocked process list, frame table, and individual page tables are recorded periodically at intervals of 500 ms of simulated time.

Verbose mode additionally records the memory layout following every page fault.

Log file output is limited to 10,000 lines.

Upon successful completion, OSS reports the following statistics:

| Metric | Description |
|---|---|
| Page Faults | Number of requests for nonresident pages |
| Page Hits | Number of requests for resident pages |
| Page Fault Percentage | Percentage of memory requests resulting in page faults |
| Memory Reads | Total number of read requests |
| Memory Writes | Total number of write requests |
| DirtyBit Flipped | Number of recorded dirty bit set operations |

The page fault percentage is calculated as:

```text
Page Fault Percentage =
    Page Faults / (Page Faults + Page Hits) × 100
```

## Compilation

Compile the project using:

```bash
make
```

The Makefile generates two executables:

- `oss` – Operating system simulator.
- `user` – Child process.

To remove generated executables and object files:

```bash
make clean
```

## Execution

### Command-Line Arguments

| Argument | Description |
|---|---|
| `-h` | Displays the help message |
| `-n` | Total number of processes to launch (1–20) |
| `-s` | Maximum concurrent processes (1–18) |
| `-t` | Configures child process execution lifetime |
| `-i` | Minimum simulated interval between process launches |
| `-f` | Specifies the log file |
| `-v` | Enables verbose logging |

### Standard Execution

```bash
./oss -n 10 -s 4 -t 0.5 -i 0.2 -f log.txt
```

### Verbose Execution

```bash
./oss -n 10 -s 4 -t 0.5 -i 0.2 -f log.txt -v
```

## Project Challenges and Solutions

### Blocked Process Management and C++ Reference Semantics

The primary implementation challenge involved unblocking processes after their simulated memory operations had completed.

During testing, debugging statements indicated that a process had been unblocked and returned to the ready queue. However, the process table continued to identify the process as blocked.

After several hours of tracing program execution, the issue was identified within the range-based loop used to iterate through the process table.

The original implementation used:

```cpp
for (auto i : processTable)
```

This caused each iteration to operate on a temporary copy of the PCB rather than the original structure. Consequently, modifications to the blocked state were discarded after each iteration.

The issue was resolved by modifying the loop to use reference semantics:

```cpp
for (auto& i : processTable)
```

This allowed modifications to persist within the original process table and restored consistency between the PCB and ready queue.

This experience reinforced the importance of understanding C++ value semantics, reference semantics, and persistent modifications to shared data structures.

## Testing and Validation

The following areas provide the basis for functional validation:

- Logical address generation and page number extraction.
- Page hit and page fault handling.
- Physical memory frame allocation.
- LRU frame selection.
- Page table and frame table consistency.
- Dirty bit tracking.
- Simulated disk I/O delays.
- Process blocking and unblocking.
- Memory reclamation following process termination.
- Standard and verbose logging.
- Shared memory and message queue cleanup.

## Generative AI Disclosure

**Generative AI Used:** ChatGPT

### Prompt

> I unblock the process. Update the table. Print the table. And yet it still shows it as blocked. What the hell

### Summary

ChatGPT was consulted after several hours of independently investigating an inconsistency between the process table and ready queue.

After reviewing the `unblockProcess()` function, ChatGPT identified that the range-based loop was iterating through the process table by value rather than by reference.

Adding the missing reference operator resolved the issue and allowed modifications to persist within the original Process Control Blocks.

This experience reinforced the distinction between value and reference semantics in C++, particularly when modifying elements within arrays and other data structures.

## Academic Context

This project was developed as part of CMP SCI 4760 – Operating Systems and represents the final implementation in a six-project operating system simulation series.

| Project | Primary Concepts |
|---|---|
| 1 | Process Creation and Management |
| 2 | Simulated System Clock and Shared Memory |
| 3 | Message-Based Interprocess Communication |
| 4 | Multilevel Feedback Queue CPU Scheduling |
| 5 | Resource Management and Deadlock Detection |
| 6 | Virtual Memory Management and LRU Page Replacement |

Collectively, these projects demonstrate practical experience with Linux system programming, operating system algorithms, process synchronization, memory management, debugging, and performance analysis.
