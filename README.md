# POSIX Shell (C)

A Unix-like POSIX shell in C with command execution, pipes, redirection, job control, signals, and persistent history.

---

## How to Start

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

## What It Can Do

| Feature | Example |
|--------|---------|
| Run any program with arguments | `ls -la`, `gcc file.c -o prog` |
| Pipes (single and multiple) | `ls \| grep txt`, `ps aux \| grep root \| wc -l` |
| Redirection | `ls > out.txt`, `cat < in.txt`, `echo hi >> log.txt` |
| Background jobs | `sleep 10 &` → prints `[1] <pid>` |
| Job control | `jobs`, `fg %1`, `bg %1` |
| Command sequencing | `ls ; pwd ; echo done` (use `;` between commands) |
| Built-in commands | `cd`, `exit`, `history`, `jobs`, `fg`, `bg` |
| Persistent history | Saved to `~/.shell_history`; type `history` to view |

**Built-ins:**

- **cd [dir]** — Change directory (default: `$HOME`)
- **exit [n]** — Exit shell with status n
- **history** — Show last 100 commands
- **jobs** — List background/stopped jobs
- **fg [%n]** — Bring job n to foreground
- **bg [%n]** — Send SIGCONT to job n

**Signals:** Ctrl+C and Ctrl+Z do not kill/stop the shell; child processes are reaped (no zombies).

**Build:** Compiles with `-Wall -Wextra -Werror -std=c11 -pedantic` (zero warnings).

---

## Quick Test Commands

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

## Resume / Portfolio

**Worth adding?** Yes. A POSIX shell in C demonstrates systems programming and Unix APIs.

**Suggested bullets:**

- Implemented a POSIX-style shell in C with command execution, pipes, I/O redirection, and job control.
- Used `fork`/`exec`/`waitpid`, `pipe`/`dup2`, `sigaction`, and file descriptors; built-ins: `cd`, `exit`, `jobs`, `fg`, `bg`, `history`.
- Compiled with `-Wall -Wextra -Werror`; persistent history and sequencing (`;`); no zombie processes.
