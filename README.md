<h1 align="center">POSIX Shell (C)</h1>

<p align="center">
  <strong>A Unix-like POSIX shell written in C</strong><br/>
  Command execution · Pipes · Redirection · Job control · Signal handling · Persistent history
</p>

<p align="center">
  <a href="#-features">Features</a> •
  <a href="#-how-to-start">Quick Start</a> •
  <a href="#-low-level-design-lld">Design</a> •
  <a href="#-sequence-diagrams">Sequence Diagrams</a> •
  <a href="#-resume--portfolio">Resume Notes</a>
</p>

`C11` · `gcc -Wall -Wextra -Werror -pedantic` · `POSIX (fork/exec/pipe/signal)`

---

## Table of Contents

- [Project Overview](#-project-overview)
- [Motivation & Problem Statement](#-motivation--problem-statement)
- [Features](#-features)
- [System Architecture](#-system-architecture)
- [High-Level Design (HLD)](#-high-level-design-hld)
- [Low-Level Design (LLD)](#-low-level-design-lld)
- [Core Data Structures](#-core-data-structures)
- [Limits & Constants](#-limits--constants)
- [Sequence Diagrams](#-sequence-diagrams)
- [How to Start](#-how-to-start)
- [Quick Test Commands](#-quick-test-commands)
- [Built-in Commands](#-built-in-commands)
- [Signal Handling](#-signal-handling)
- [Design Decisions](#-design-decisions)
- [Trade-offs & Known Limitations](#-trade-offs--known-limitations)
- [Future Improvements](#-future-improvements)
- [Common Errors & Troubleshooting](#-common-errors--troubleshooting)
- [Testing Guide](#-testing-guide)
- [Resume / Portfolio](#-resume--portfolio)
- [License](#-license)

---

## 📌 Project Overview

This is a **POSIX-style command-line shell** implemented from scratch in C, built directly on top of the operating system's process and I/O primitives — `fork`, `execvp`, `pipe`, `dup2`, `waitpid`, and `sigaction`. It reproduces the core behavior of a real Unix shell: running programs, chaining them with pipes, redirecting input/output, backgrounding long-running jobs, and surviving Ctrl+C / Ctrl+Z without dying.

| Attribute | Detail |
|-----------|--------|
| **Project type** | Command-line shell / systems programming |
| **Language** | C (C11) |
| **Core APIs** | `fork`, `execvp`, `pipe`, `dup2`, `waitpid`, `sigaction`, `open` |
| **Build** | `gcc -Wall -Wextra -Werror -std=c11 -pedantic` (zero warnings) |
| **Persistence** | Command history saved to `~/.shell_history` |
| **Entry point** | `main.c` |

---

## 🎯 Motivation & Problem Statement

A shell looks simple from the outside — type a command, see it run — but underneath it has to solve several classic systems-programming problems correctly at once:

1. **Process lifecycle** — spawning child processes without leaking zombies, and correctly reporting their exit status.
2. **I/O plumbing** — wiring multiple processes together with pipes so data flows `cmd1 | cmd2 | cmd3` without deadlocking on unclosed file descriptors.
3. **Signal semantics** — the shell itself must never die from Ctrl+C, but a running child should still be interruptible; stopped jobs need to be tracked, not lost.
4. **Job control** — background (`&`) and foreground (`fg`/`bg`) jobs need consistent bookkeeping even as processes exit asynchronously.

This project builds each of these up incrementally (tracked internally as "phases" — parsing, execution, pipes, redirection, signals, job control, sequencing, history) so that every piece of shell behavior maps to a specific, identifiable chunk of code rather than being tangled together.

---

## ✨ Features

| Feature | Example | Notes |
|---------|---------|-------|
| **Run any program with arguments** | `ls -la`, `gcc file.c -o prog` | Uses `fork` + `execvp`, so anything on `$PATH` works |
| **Pipes (single and multiple)** | `ls \| grep txt`, `ps aux \| grep root \| wc -l` | Up to `MAX_PIPES` (16) stages |
| **Redirection** | `ls > out.txt`, `cat < in.txt`, `echo hi >> log.txt` | `<` input, `>` truncate, `>>` append |
| **Background jobs** | `sleep 10 &` → prints `[1] <pid>` | Shell does not block; job tracked internally |
| **Job control** | `jobs`, `fg %1`, `bg %1` | List, resume in foreground, resume in background |
| **Command sequencing** | `ls ; pwd ; echo done` | `;`-separated commands run one after another |
| **Built-in commands** | `cd`, `exit`, `history`, `jobs`, `fg`, `bg` | Handled in-process, not forked |
| **Persistent history** | Saved to `~/.shell_history` | Loaded on startup, appended on every command |
| **Zombie-free** | — | `SIGCHLD` handler + explicit reap loop |
| **Crash-resistant to Ctrl+C/Ctrl+Z** | — | `SIGINT`/`SIGTSTP` ignored at the shell level |

---

## 🏗 System Architecture

```mermaid
flowchart TD
    U[User Input] --> RL[Read Line - fgets]
    RL --> SEQ["Split by ';' - sequencing"]
    SEQ --> RUN["run_line() per segment"]
    RUN --> PIPE["Split by '|' - pipeline segments"]
    PIPE --> PARSE["parse_args() per segment"]
    PARSE --> REDIR["parse_redir() - extract <, >, >>"]
    REDIR --> BUILTIN{Built-in?}
    BUILTIN -->|yes: cd/exit/jobs/fg/bg/history| INPROC[Run in shell process]
    BUILTIN -->|no| EXEC{Pipeline size}
    EXEC -->|1 command| SINGLE["execute() - fork + execvp"]
    EXEC -->|2+ commands| MULTI["execute_pipeline() - fork per stage + pipe + dup2"]
    SINGLE --> WAIT[waitpid - foreground]
    MULTI --> WAIT
    SINGLE --> BG[Track pid - background]
    MULTI --> BG
    WAIT --> JOBS[(jobs table)]
    BG --> JOBS
    RUN --> HIST[history_add - append to file and memory]
```

**Reading the diagram:** every line typed at the prompt flows through the same pipeline — sequence split, pipeline split, argument parsing, redirection extraction, then either a built-in handled in-process or a real `fork`/`exec`. Background jobs and stopped jobs both land in the same in-memory `jobs` table.

---

## 📐 High-Level Design (HLD)

The shell is a **single-file, single-threaded event loop**: read a line, parse it, execute it, repeat. There is no separate parser/AST layer — parsing and execution are interleaved for simplicity, which is typical for a small POSIX-compatible shell.

| Component | Responsibility |
|-----------|-----------------|
| **Line reader** (`main`) | Reads from stdin, strips the line, hands it to sequencing |
| **Sequencer** | Splits a raw line on `;` into independent commands |
| **Pipeline splitter** (`run_line`) | Splits a single command segment on `\|` into pipeline stages |
| **Argument parser** (`parse_args`) | Tokenizes a segment into an `argv[]` array |
| **Redirection parser** (`parse_redir`) | Strips `<`, `>`, `>>` and their filenames out of `argv[]`, filling a `redir_t` |
| **Executor** (`execute`, `execute_pipeline`) | Forks, applies redirection, `execvp`s, and waits (or backgrounds) |
| **Job table** (`jobs[]`) | Tracks background and stopped processes by `pid` and `job_id` |
| **Signal handlers** | Reap zombies asynchronously (`SIGCHLD`); keep the shell alive through `SIGINT`/`SIGTSTP` |
| **History store** | In-memory ring plus append-only `~/.shell_history` file |

---

## 🔬 Low-Level Design (LLD)

### Single Command Execution Path

1. `run_line` splits the segment on `\|`; with one stage, `execute()` is called directly.
2. `parse_redir` strips `<`/`>`/`>>` tokens out of `argv[]` and fills a `redir_t`.
3. `fork()`. In the child: `apply_redir()` opens files and `dup2`s them onto stdin/stdout, then `execvp(argv[0], argv)`. On `execvp` failure, the child prints an error and exits with status `127`.
4. In the parent (foreground case): `waitpid()` blocks until the child exits or stops.
   - `WIFSTOPPED` → the process is registered in the `jobs[]` table with a fresh `job_id`, and `"[%d]+ Stopped %s"` is printed.
   - `WIFEXITED` → the exit status is returned up to `run_line`.
5. In the parent (background case, trailing `&`): the child's `pid` is returned immediately without waiting; `run_line` registers it in `jobs[]` and prints `"[%d] %d"` (job id and pid).

### Pipeline Execution Path

1. `execute_pipeline` creates `n_cmds - 1` pipes up front.
2. It forks once per pipeline stage. Each child:
   - Applies its own redirection (a stage can still have its own `<`/`>` alongside the pipe).
   - `dup2`s the previous pipe's read end onto stdin (if not the first stage) and the current pipe's write end onto stdout (if not the last stage).
   - Closes **all** pipe file descriptors before `execvp` — a classic source of pipeline deadlocks if skipped.
3. The parent closes every pipe fd immediately after forking all children (it never reads/writes the pipes itself).
4. Foreground case: the parent `waitpid`s on every child; the pipeline's exit status is taken from the **last** stage.
5. Background case: only the **first** stage's `pid` is returned for job tracking (matching common shell behavior of reporting the pipeline by its first process).

### Job Control Path (`jobs` / `fg` / `bg`)

- **`jobs`** — walks the in-memory `jobs[]` array and prints `job_id`, `pid`, and the original command string for each still-tracked process.
- **`fg [%n]`** — resolves a job by id (or defaults to the most recent), `waitpid`s on its `pid` to bring it back into the foreground synchronously, then removes it from the table.
- **`bg [%n]`** — resolves a job by id and sends `SIGCONT`, letting a stopped job continue running in the background without the shell blocking on it.

### Zombie Reaping

Two independent mechanisms cooperate:
- A `SIGCHLD` handler (`sigchld_handler`) reaps any child that exits asynchronously (e.g., a background job finishing while the shell is blocked on `fgets`), using `waitpid(-1, &status, WNOHANG)` in a loop.
- An explicit `reap_zombies()` call at the top of every prompt loop iteration catches anything the signal handler might have missed between iterations.

Both remove the finished process from the `jobs[]` table by `pid`, compacting the array.

### History

- On startup, `history_load()` reads `~/.shell_history` line by line into an in-memory array (capped at `MAX_HISTORY`).
- After every line is fully processed (including multi-command `;` lines), `history_add()` appends the **raw original line** to both the file and the in-memory list.
- `history` (built-in) prints the most recent 100 entries with 1-based indexing.

---

## 🗂 Core Data Structures

```c
typedef struct {
    pid_t pid;
    int   job_id;
    char  cmd[MAX_LINE];
} job_t;

typedef struct {
    const char *in_file;   // set by `<`
    const char *out_file;  // set by `>` or `>>`
    int         append;    // 1 if `>>`, 0 if `>`
} redir_t;
```

| Structure | Purpose |
|-----------|---------|
| `job_t` | One entry per background/stopped process: pid, assigned job id, and the command line that started it |
| `redir_t` | Parsed redirection targets for a single pipeline stage, consumed by `apply_redir()` in the child before `execvp` |
| `jobs[MAX_JOBS]` | Flat array acting as the job table; compacted (not tombstoned) when a job is reaped |
| `history_buf[MAX_HISTORY][MAX_LINE]` / `history_list[]` | Fixed backing storage plus a pointer array for command history |

---

## 📏 Limits & Constants

| Constant | Value | Meaning |
|----------|-------|---------|
| `MAX_LINE` | 4096 | Max characters per input line |
| `MAX_ARGS` | 256 | Max tokens in a single command's `argv[]` |
| `MAX_JOBS` | 64 | Max concurrently tracked background/stopped jobs |
| `MAX_PIPES` | 16 | Max pipeline stages (`cmd1 \| cmd2 \| ... \| cmd16`) |
| `MAX_SEQ` | 32 | Max `;`-separated commands per input line |
| `MAX_HISTORY` | 1024 | Max in-memory history entries |

---

## 🔄 Sequence Diagrams

### Foreground Pipeline Execution

```mermaid
sequenceDiagram
    participant Shell
    participant C1 as Child (stage 1)
    participant C2 as Child (stage 2)

    Shell->>Shell: parse "ls | grep txt"
    Shell->>Shell: pipe(pipe_fds)
    Shell->>C1: fork()
    C1->>C1: dup2(pipe write end to stdout), close all pipe fds
    C1->>C1: execvp("ls", ["ls"])
    Shell->>C2: fork()
    C2->>C2: dup2(pipe read end to stdin), close all pipe fds
    C2->>C2: execvp("grep", ["grep","txt"])
    Shell->>Shell: close all pipe fds (parent)
    Shell->>Shell: waitpid on C1, then C2
    C2-->>Shell: exit status (last stage)
```

### Background Job Then `jobs` / `fg`

```mermaid
sequenceDiagram
    participant Shell
    participant Child

    Shell->>Child: fork() + execvp("sleep", ["sleep","10"])
    Note over Shell: trailing "&" detected, no waitpid
    Shell->>Shell: register in jobs[] as [1]
    Shell-->>User: prints "[1] <pid>"

    User->>Shell: jobs
    Shell-->>User: "[1] Running <pid> sleep 10 &"

    User->>Shell: fg %1
    Shell->>Child: waitpid(pid, &status, 0)
    Note over Shell: shell blocks until Child exits
    Child-->>Shell: exit status
    Shell->>Shell: remove job [1] from jobs[]
```

### Signal-Safe Cleanup of a Background Job

```mermaid
sequenceDiagram
    participant Shell
    participant Kernel
    participant Child

    Child->>Kernel: process exits (async, while shell is at prompt)
    Kernel-->>Shell: SIGCHLD delivered
    Shell->>Shell: sigchld_handler() runs waitpid(-1, WNOHANG) loop
    Shell->>Shell: remove matching pid from jobs[]
    Note over Shell: next reap_zombies() call at top of loop is a safety net
```

---

## 🚀 How to Start

### 1. Prerequisites

You need **gcc**. On Ubuntu/Debian (WSL):

```bash
sudo apt install build-essential
```

(This gives you `gcc` and `make`.)

### 2. Build

**Option A — using make:**

```bash
cd zzz_shellproject
make
```

**Option B — using the build script (no make):**

```bash
cd zzz_shellproject
chmod +x build.sh
./build.sh
```

**Option C — gcc directly:**

```bash
cd zzz_shellproject
gcc -Wall -Wextra -Werror -std=c11 -pedantic -o shell main.c
```

### 3. Run

```bash
./shell
```

You will see a prompt: `$`

### 4. Exit

Type `exit` or press **Ctrl+D**.

---

## 🧪 Quick Test Commands

Inside the shell (`$` prompt):

```bash
ls
pwd
echo hello world
ls | head -3
echo hi > t.txt ; cat t.txt
sleep 3 &
jobs
history
cd /tmp
pwd
exit
```

---

## 🧩 Built-in Commands

| Built-in | Usage | Behavior |
|----------|-------|----------|
| `cd [dir]` | `cd /tmp` | Changes directory; defaults to `$HOME` if no argument given |
| `exit [n]` | `exit 0` | Exits the shell immediately with status `n` (default `0`) |
| `history` | `history` | Prints the last 100 commands, 1-based index |
| `jobs` | `jobs` | Lists all tracked background/stopped jobs |
| `fg [%n]` | `fg %1` | Brings job `n` to the foreground and waits for it (defaults to the most recent job) |
| `bg [%n]` | `bg %1` | Sends `SIGCONT` to job `n`, resuming it in the background |

Built-ins run **in the shell process itself** — they are not forked, which is why `cd` and `exit` actually affect the shell's own state.

---

## 📡 Signal Handling

| Signal | Shell Behavior | Why |
|--------|------------------|-----|
| `SIGCHLD` | Handled by `sigchld_handler`; reaps exited children via `waitpid(-1, WNOHANG)` in a loop | Prevents zombie processes from background jobs finishing asynchronously |
| `SIGINT` (Ctrl+C) | Ignored at the shell level | The shell itself must never be killed by Ctrl+C; a running foreground child still receives and can react to it independently |
| `SIGTSTP` (Ctrl+Z) | Ignored at the shell level | Same rationale — stopping the shell process itself would be unrecoverable from the same terminal |

> **Note:** Terminal process-group control (`setpgid`/`tcsetpgrp`) is deliberately skipped in this implementation to avoid the shell itself being suspended in certain terminal environments (e.g., WSL). This is a documented simplification — see [Trade-offs & Known Limitations](#-trade-offs--known-limitations).

---

## 🧠 Design Decisions

| Decision | Rationale |
|----------|-----------|
| **Single-file implementation** | Keeps the whole control flow (parse → pipeline → exec → job table) inspectable without jumping across translation units |
| **Fixed-size arrays over dynamic allocation** | Predictable memory use, no `malloc` failure paths to handle mid-parse; trades flexibility for simplicity and safety |
| **Parsing and execution interleaved** | No separate AST; appropriate for the grammar's small surface (`;`, `\|`, `<`, `>`, `>>`, `&`) |
| **Built-ins run in-process, not forked** | `cd` and `exit` must mutate the shell's own state, which a forked child cannot do |
| **SIGCHLD handler + explicit reap loop** | Belt-and-suspenders: the handler catches async exits, the loop catches anything missed between signal delivery and the next prompt |
| **Skip `setpgid`/`tcsetpgrp`** | Avoids the shell itself being stopped when reclaiming the terminal in some environments (notably WSL), at the cost of full job-control terminal semantics |
| **History file is append-only, loaded once** | Simple and durable; avoids rewriting the whole file on every command |

---

## ⚖️ Trade-offs & Known Limitations

| Choice | Benefit | Cost |
|--------|---------|------|
| No process groups / terminal control transfer | Shell never gets stuck stopped in restrictive terminals (e.g., WSL) | `Ctrl+C`/`Ctrl+Z` targeting a *specific* foreground job in a pipeline is less precise than a fully job-control-compliant shell |
| Fixed-size buffers (`MAX_LINE`, `MAX_ARGS`, etc.) | No dynamic allocation, no OOM handling needed | Very long commands, deeply chained pipelines, or huge history are silently truncated/capped rather than growing |
| No quoting/escaping support | Simple whitespace tokenizer | Arguments containing spaces (e.g., `echo "hello world"`) are not handled as a single token |
| No environment variable expansion (`$VAR`) | Simple, predictable parsing | Scripts relying on variable substitution won't work as in `bash` |
| Background pipeline tracked by first stage's pid only | Matches common shell convention for reporting | `fg`/`bg` on a backgrounded pipeline only directly controls the first stage's process |

---

## 🔮 Future Improvements

- [ ] Quoting and escaping (`"..."`, `'...'`, `\`) in the tokenizer
- [ ] Environment variable expansion (`$HOME`, `$?`, etc.)
- [ ] Proper process-group based job control (`setpgid` + `tcsetpgrp`) with a terminal-safety fallback
- [ ] Tab completion and line editing (readline/linenoise integration)
- [ ] Wildcard/glob expansion (`*.txt`)
- [ ] Configurable prompt (`PS1`-style)
- [ ] Unit tests around `parse_args` / `parse_redir` in isolation

---

## 🐛 Common Errors & Troubleshooting

| Symptom | Likely Cause | Fix |
|---------|----------------|-----|
| `command: No such file or directory` | Program not on `$PATH`, or typo | Check `which <command>`, or use the full path |
| Pipeline hangs forever | (If modifying the code) a pipe fd wasn't closed in some branch | Ensure **every** fork'd child closes **all** pipe fds after `dup2`, and the parent closes all of them too |
| Redirection file not created | Directory doesn't exist, or permissions issue | `apply_redir` calls `perror()` on failure — check the printed filename and permission bits |
| `jobs` shows a job that already finished | Reaping happened between the last `jobs` and now | Expected — job table only reflects state at reap time; run `jobs` again |
| Ctrl+C doesn't stop a foreground child | Signal is ignored at the **shell** level, not necessarily at the child's | The child inherits default signal disposition unless it also ignores `SIGINT`; if it hangs, check the child program itself |
| History not persisting across sessions | `$HOME` not set, or no write permission to `~/.shell_history` | Check `echo $HOME` and file permissions in that directory |

---

## ✅ Testing Guide

### Manual Smoke Test

```bash
$ echo hello world
$ ls | head -3
$ echo hi > t.txt ; cat t.txt
$ echo more >> t.txt ; cat t.txt
$ sleep 5 &
$ jobs
$ fg %1
$ cd /tmp ; pwd     # note: && is not supported; use ; or separate commands
$ history
$ exit 3
```

Confirm the exit code by checking `$?` in your outer/host shell after `./shell` exits.

### Signal Test

```bash
./shell
$ sleep 100
# Press Ctrl+C — the shell should remain alive and re-print the prompt
$ sleep 100
# Press Ctrl+Z — the job should be listed as "Stopped" and appear in `jobs`
$ bg %1
$ jobs
$ fg %1
```

### Build Verification

```bash
gcc -Wall -Wextra -Werror -std=c11 -pedantic -o shell main.c
echo $?   # expect 0 — zero warnings, zero errors
```

---

## 📄 Resume / Portfolio

**Worth adding?** Yes — a POSIX shell in C demonstrates real systems programming and direct use of Unix APIs, not just application-level code.

**Suggested bullets:**

- Implemented a POSIX-style shell in C with command execution, pipes, I/O redirection, and job control.
- Used `fork`/`exec`/`waitpid`, `pipe`/`dup2`, `sigaction`, and file descriptors; built-ins: `cd`, `exit`, `jobs`, `fg`, `bg`, `history`.
- Compiled with `-Wall -Wextra -Werror`; persistent history and command sequencing (`;`); no zombie processes.

---

## 📄 License

No license file is currently specified for this project. Add a `LICENSE` file (e.g., MIT) if you intend to share or open-source it.
