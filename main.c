#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>

#define MAX_LINE    4096
#define MAX_ARGS    256
#define MAX_JOBS    64
#define MAX_PIPES   16
#define MAX_SEQ     32   
#define MAX_HISTORY 1024

typedef struct {
	pid_t pid;
	int   job_id;
	char  cmd[MAX_LINE];
} job_t;

static job_t jobs[MAX_JOBS];
static int   job_count;
static int   next_job_id = 1;

/* Redirection: after parsing, in_file/out_file point to filename or NULL; append for >> */
typedef struct {
	const char *in_file;
	const char *out_file;
	int         append;
} redir_t;

/* History */
static char *history_list[MAX_HISTORY];
static int   history_count;
static char  history_buf[MAX_HISTORY][MAX_LINE];

/* Trim leading/trailing whitespace; return pointer into line or NULL if empty. */
static char *trim(char *line)
{
	while (*line == ' ' || *line == '\t') line++;
	if (!*line) return NULL;
	char *end = line + strlen(line) - 1;
	while (end > line && (*end == ' ' || *end == '\t' || *end == '\n')) *end-- = '\0';
	return *line ? line : NULL;
}

/* Split line into argv[]; max MAX_ARGS. Returns number of args, 0 if empty. */
static int parse_args(char *line, char *argv[MAX_ARGS])
{
	line = trim(line);
	if (!line) return 0;
	int n = 0;
	char *p = line;
	while (n < MAX_ARGS - 1) {
		while (*p == ' ' || *p == '\t') p++;
		if (!*p) break;
		argv[n++] = p;
		while (*p && *p != ' ' && *p != '\t') p++;
		if (*p) *p++ = '\0';
	}
	argv[n] = NULL;
	return n;
}

/* Phase 5: Parse redirection from argv; remove >, >>, < and filename. Fill *r. */
static void parse_redir(char *argv[MAX_ARGS], redir_t *r)
{
	r->in_file = NULL;
	r->out_file = NULL;
	r->append = 0;
	int i = 0, j = 0;
	while (argv[i]) {
		if (strcmp(argv[i], "<") == 0 && argv[i + 1]) {
			r->in_file = argv[i + 1];
			i += 2;
			continue;
		}
		if (strcmp(argv[i], ">") == 0 && argv[i + 1]) {
			r->out_file = argv[i + 1];
			r->append = 0;
			i += 2;
			continue;
		}
		if (strcmp(argv[i], ">>") == 0 && argv[i + 1]) {
			r->out_file = argv[i + 1];
			r->append = 1;
			i += 2;
			continue;
		}
		argv[j++] = argv[i++];
	}
	argv[j] = NULL;
}

/* Phase 5: Apply redirection in child (open, dup2, close). Return 0 on success, -1 on error. */
static int apply_redir(const redir_t *r)
{
	if (r->in_file) {
		int fd = open(r->in_file, O_RDONLY);
		if (fd < 0) {
			perror(r->in_file);
			return -1;
		}
		dup2(fd, STDIN_FILENO);
		close(fd);
	}
	if (r->out_file) {
		int flags = O_WRONLY | O_CREAT | (r->append ? O_APPEND : O_TRUNC);
		int fd = open(r->out_file, flags, 0644);
		if (fd < 0) {
			perror(r->out_file);
			return -1;
		}
		dup2(fd, STDOUT_FILENO);
		close(fd);
	}
	return 0;
}

/* Phase 10: History file path */
static void history_path(char *buf, size_t size)
{
	const char *home = getenv("HOME");
	if (home && *home) snprintf(buf, size, "%s/.shell_history", home);
	else snprintf(buf, size, ".shell_history");
}

/* Phase 10: Load history from file */
static void history_load(void)
{
	char path[MAX_LINE];
	history_path(path, sizeof(path));
	FILE *f = fopen(path, "r");
	if (!f) return;
	history_count = 0;
	while (history_count < MAX_HISTORY && fgets(history_buf[history_count], MAX_LINE, f)) {
		char *p = strchr(history_buf[history_count], '\n');
		if (p) *p = '\0';
		char *t = trim(history_buf[history_count]);
		if (t && *t) {
			history_list[history_count] = history_buf[history_count];
			history_count++;
		}
	}
	fclose(f);
}

/* Phase 10: Add line and save to file */
static void history_add(const char *line)
{
	if (!line) return;
	while (*line == ' ' || *line == '\t') line++;
	if (!*line || *line == '\n') return;
	char path[MAX_LINE];
	history_path(path, sizeof(path));
	FILE *f = fopen(path, "a");
	if (f) {
		fprintf(f, "%s\n", line);
		fclose(f);
	}
	if (history_count < MAX_HISTORY) {
		strncpy(history_buf[history_count], line, MAX_LINE - 1);
		history_buf[history_count][MAX_LINE - 1] = '\0';
		history_list[history_count] = history_buf[history_count];
		history_count++;
	}
}

/* No-op handler so shell never stops on Ctrl+Z / Ctrl+C (SIG_IGN can be ignored on some systems) */
static void ignore_signal(int sig) { (void)sig; }

/* Phase 7: SIGCHLD handler — reap zombies */
static void sigchld_handler(int sig)
{
	(void)sig;
	int status;
	pid_t pid;
	while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
		for (int i = 0; i < job_count; i++) {
			if (jobs[i].pid == pid) {
				for (int j = i; j < job_count - 1; j++) jobs[j] = jobs[j + 1];
				job_count--;
				break;
			}
		}
	}
}

/* Reap any exited children (prevent zombies). Uses waitpid(..., WNOHANG). */
static void reap_zombies(void)
{
	int status;
	pid_t pid;
	while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
		(void)status;
		for (int i = 0; i < job_count; i++) {
			if (jobs[i].pid == pid) {
				for (int j = i; j < job_count - 1; j++)
					jobs[j] = jobs[j + 1];
				job_count--;
				break;
			}
		}
	}
}

/* Execute single command. If background, don't wait; set *out_pid and return 0.
 * Phase 5: redirection. stopped_cmd used when child is stopped (Ctrl+Z). */
static int execute(char *argv[], int background, pid_t *out_pid, const char *stopped_cmd)
{
	if (!argv[0]) return 0;

	redir_t r;
	parse_redir(argv, &r);

	pid_t pid = fork();
	if (pid < 0) {
		perror("fork");
		return -1;
	}
	if (pid == 0) {
		if (apply_redir(&r) < 0) exit(1);
		execvp(argv[0], argv);
		perror(argv[0]);
		exit(127);
	}

	if (background) {
		*out_pid = pid;
		return 0;
	}

	/* Skip setpgid/tcsetpgrp to avoid shell being stopped in WSL when taking terminal back */
	int status;
	if (waitpid(pid, &status, 0) < 0) {
		perror("waitpid");
		return -1;
	}

	if (WIFSTOPPED(status)) {
		int jid = next_job_id++;
		if (job_count < MAX_JOBS) {
			jobs[job_count].pid = pid;
			jobs[job_count].job_id = jid;
			strncpy(jobs[job_count].cmd, stopped_cmd ? stopped_cmd : argv[0], MAX_LINE - 1);
			jobs[job_count].cmd[MAX_LINE - 1] = '\0';
			job_count++;
		}
		printf("[%d]+  Stopped    %s\n", jid, stopped_cmd ? stopped_cmd : argv[0]);
		return 0;
	}
	if (WIFEXITED(status))
		return WEXITSTATUS(status);
	return -1;
}

/* Execute pipeline: cmd[0] | cmd[1] | ... | cmd[n_cmds-1]. Phase 5: redir per cmd. Phase 8: pgid. */
static int execute_pipeline(char *cmd_argv[MAX_PIPES + 1][MAX_ARGS], int n_cmds,
                            int background, pid_t *out_pid)
{
	if (n_cmds <= 0) return 0;
	if (n_cmds == 1) return execute(cmd_argv[0], background, out_pid, NULL);

	int pipe_fds[MAX_PIPES][2];
	for (int i = 0; i < n_cmds - 1; i++) {
		if (pipe(pipe_fds[i]) < 0) {
			perror("pipe");
			return -1;
		}
	}

	pid_t pids[MAX_PIPES + 1];
	for (int i = 0; i < n_cmds; i++) {
		pids[i] = fork();
		if (pids[i] < 0) {
			perror("fork");
			while (--i >= 0) waitpid(pids[i], NULL, 0);
			for (int j = 0; j < n_cmds - 1; j++) { (void)close(pipe_fds[j][0]); (void)close(pipe_fds[j][1]); }
			return -1;
		}
		if (pids[i] == 0) {
			redir_t r;
			parse_redir(cmd_argv[i], &r);
			if (apply_redir(&r) < 0) exit(1);
			if (i > 0) dup2(pipe_fds[i - 1][0], STDIN_FILENO);
			if (i < n_cmds - 1) dup2(pipe_fds[i][1], STDOUT_FILENO);
			for (int j = 0; j < n_cmds - 1; j++) {
				(void)close(pipe_fds[j][0]);
				(void)close(pipe_fds[j][1]);
			}
			execvp(cmd_argv[i][0], cmd_argv[i]);
			perror(cmd_argv[i][0]);
			exit(127);
		}
	}

	for (int i = 0; i < n_cmds - 1; i++) {
		(void)close(pipe_fds[i][0]);
		(void)close(pipe_fds[i][1]);
	}

	/* Skip setpgid/tcsetpgrp to avoid shell being stopped in WSL */

	if (background) {
		*out_pid = pids[0];
		return 0;
	}

	int status = 0;
	for (int i = 0; i < n_cmds; i++) {
		int wstatus;
		if (waitpid(pids[i], &wstatus, 0) < 0) {
			perror("waitpid");
			status = -1;
		} else if (i == n_cmds - 1 && WIFEXITED(wstatus)) {
			status = WEXITSTATUS(wstatus);
		}
	}
	return status;
}

/* Phase 11: Built-in cd */
static int do_cd(char *argv[])
{
	const char *dir = argv[1] ? argv[1] : getenv("HOME");
	if (!dir) dir = ".";
	if (chdir(dir) < 0) {
		perror(dir);
		return -1;
	}
	return 0;
}

/* Phase 11/6: Built-in jobs */
static void do_jobs(void)
{
	for (int i = 0; i < job_count; i++)
		printf("[%d] Running    %d  %s\n", jobs[i].job_id, (int)jobs[i].pid, jobs[i].cmd);
}

/* Phase 11/6: Built-in fg — wait for job */
static int do_fg(char *argv[])
{
	int jid = argv[1] ? (argv[1][0] == '%' ? atoi(argv[1] + 1) : atoi(argv[1])) : (job_count ? jobs[0].job_id : 0);
	if (jid <= 0) { fprintf(stderr, "fg: no job\n"); return -1; }
	int idx = -1;
	for (int i = 0; i < job_count; i++) if (jobs[i].job_id == jid) { idx = i; break; }
	if (idx < 0) { fprintf(stderr, "fg: job %d not found\n", jid); return -1; }
	pid_t pid = jobs[idx].pid;
	/* Skip tcsetpgrp to avoid shell being stopped in WSL */
	int status;
	waitpid(pid, &status, 0);
	for (int j = idx; j < job_count - 1; j++) jobs[j] = jobs[j + 1];
	job_count--;
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* Phase 11/6: Built-in bg — send SIGCONT */
static int do_bg(char *argv[])
{
	int jid = argv[1] ? (argv[1][0] == '%' ? atoi(argv[1] + 1) : atoi(argv[1])) : (job_count ? jobs[0].job_id : 0);
	if (jid <= 0) { fprintf(stderr, "bg: no job\n"); return -1; }
	for (int i = 0; i < job_count; i++) {
		if (jobs[i].job_id == jid) {
			kill(jobs[i].pid, SIGCONT);
			return 0;
		}
	}
	fprintf(stderr, "bg: job %d not found\n", jid);
	return -1;
}

/* Phase 11: Built-in history */
static void do_history(void)
{
	int start = history_count > 100 ? history_count - 100 : 0;
	for (int i = start; i < history_count; i++)
		printf("%5d  %s\n", i + 1, history_list[i]);
}

/* Run one "command line" (may contain | and &). Returns 1 to exit. */
static int run_line(char *line_copy)
{
	int n_cmds = 0;
	char *segments[MAX_PIPES + 1];
	char *p = line_copy;
	while (n_cmds <= MAX_PIPES && *p) {
		segments[n_cmds++] = p;
		while (*p && *p != '|') p++;
		if (*p) *p++ = '\0';
	}
	if (n_cmds == 0) return 0;

	char *pipe_argv[MAX_PIPES + 1][MAX_ARGS];
	int ok = 1;
	for (int i = 0; i < n_cmds && ok; i++) {
		char *seg = trim(segments[i]);
		if (!seg) { ok = 0; break; }
		int n = parse_args(seg, pipe_argv[i]);
		if (n == 0 || !pipe_argv[i][0]) { ok = 0; break; }
	}
	if (!ok) return 0;

	int background = 0;
	int last_n = 0;
	while (pipe_argv[n_cmds - 1][last_n]) last_n++;
	if (last_n > 0 && strcmp(pipe_argv[n_cmds - 1][last_n - 1], "&") == 0) {
		pipe_argv[n_cmds - 1][last_n - 1] = NULL;
		background = 1;
	}

	/* Built-ins (single command only) */
	if (n_cmds == 1) {
		if (strcmp(pipe_argv[0][0], "exit") == 0) {
			int code = pipe_argv[0][1] ? atoi(pipe_argv[0][1]) : 0;
			exit(code);
		}
		if (strcmp(pipe_argv[0][0], "cd") == 0) {
			do_cd(pipe_argv[0]);
			return 0;
		}
		if (strcmp(pipe_argv[0][0], "jobs") == 0) {
			do_jobs();
			return 0;
		}
		if (strcmp(pipe_argv[0][0], "fg") == 0) {
			do_fg(pipe_argv[0]);
			return 0;
		}
		if (strcmp(pipe_argv[0][0], "bg") == 0) {
			do_bg(pipe_argv[0]);
			return 0;
		}
		if (strcmp(pipe_argv[0][0], "history") == 0) {
			do_history();
			return 0;
		}
	}

	pid_t bg_pid = 0;
	if (n_cmds == 1)
		execute(pipe_argv[0], background, &bg_pid, line_copy);
	else
		execute_pipeline(pipe_argv, n_cmds, background, &bg_pid);

	if (background && bg_pid > 0) {
		int jid = next_job_id++;
		if (job_count < MAX_JOBS) {
			jobs[job_count].pid = bg_pid;
			jobs[job_count].job_id = jid;
			strncpy(jobs[job_count].cmd, line_copy, MAX_LINE - 1);
			jobs[job_count].cmd[MAX_LINE - 1] = '\0';
			job_count++;
		}
		printf("[%d] %d\n", jid, (int)bg_pid);
	}
	return 0;
}

int main(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	char line[MAX_LINE];
	char line_copy[MAX_LINE];

	/* Phase 7: Signals — SIGCHLD reap; SIGINT/SIGTSTP ignored so shell never stops on Ctrl+C/Ctrl+Z */
	struct sigaction sa;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_RESTART | SA_NOCLDSTOP;
	sa.sa_handler = sigchld_handler;
	sigaction(SIGCHLD, &sa, NULL);
	sa.sa_flags = SA_RESTART;
	sa.sa_handler = ignore_signal;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTSTP, &sa, NULL);

	/* Phase 10: Load history */
	history_load();

	for (;;) {
		reap_zombies();
		printf("$ ");
		fflush(stdout);
		if (!fgets(line, sizeof(line), stdin)) {
			if (feof(stdin)) { printf("\n"); break; }
			perror("fgets");
			continue;
		}

		/* Phase 9: Split by ; and run each part */
		size_t len = strlen(line);
		if (len >= MAX_LINE) len = MAX_LINE - 1;
		memcpy(line_copy, line, len + 1);

		char *seq[MAX_SEQ];
		int n_seq = 0;
		char *p = line_copy;
		while (n_seq < MAX_SEQ && *p) {
			seq[n_seq++] = p;
			while (*p && *p != ';') p++;
			if (*p) *p++ = '\0';
		}

		for (int s = 0; s < n_seq; s++) {
			char *part = trim(seq[s]);
			if (!part || !*part) continue;
			run_line(part);  /* run_line expects modifiable string; part is into line_copy */
		}

		/* Phase 10: Save to history (original line) */
		history_add(line);
	}

	return 0;
}
