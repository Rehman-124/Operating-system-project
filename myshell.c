#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define MAX_LINE 4096
#define MAX_TOKENS 512
#define MAX_ARGS 128
#define MAX_CMDS 32
#define MAX_JOBS 64
#define MAX_PROCS MAX_CMDS

typedef struct {
    char *argv[MAX_ARGS];
    int argc;
    char *input;
    char *output;
    int append;
} Command;

typedef enum { JOB_RUNNING, JOB_STOPPED, JOB_DONE } JobState;
typedef struct {
    int used;
    int id;
    pid_t pgid;
    pid_t pids[MAX_PROCS];
    int proc_count;
    int alive[MAX_PROCS];
    int stopped[MAX_PROCS];
    JobState state;
    char command[MAX_LINE];
} Job;

static Job jobs[MAX_JOBS];
static int next_job_id = 1;
static int interactive = 0;
static pid_t shell_pgid = 0;
static struct termios shell_tmodes;

static void free_tokens(char **t, int n) {
    for (int i = 0; i < n; ++i) free(t[i]);
}

/* Tokenizer supports single/double quotes, backslash escapes and shell operators. */
static int tokenize(const char *line, char **tokens) {
    int n = 0;
    size_t i = 0, len = strlen(line);
    while (i < len) {
        while (i < len && isspace((unsigned char)line[i])) ++i;
        if (i >= len) break;
        if (n >= MAX_TOKENS - 1) {
            fprintf(stderr, "myshell: too many tokens\n");
            free_tokens(tokens, n);
            return -1;
        }
        if (line[i] == '|' || line[i] == '<' || line[i] == '>' || line[i] == '&') {
            if (line[i] == '>' && i + 1 < len && line[i + 1] == '>') {
                tokens[n++] = strdup(">>"); i += 2;
            } else {
                char op[2] = { line[i++], '\0' };
                tokens[n++] = strdup(op);
            }
            continue;
        }
        char word[MAX_LINE];
        size_t w = 0;
        char quote = '\0';
        while (i < len) {
            char c = line[i];
            if (quote) {
                if (c == quote) { quote = '\0'; ++i; }
                else if (c == '\\' && quote == '"' && i + 1 < len) {
                    ++i; word[w++] = line[i++];
                } else { word[w++] = c; ++i; }
            } else {
                if (c == '\'' || c == '"') { quote = c; ++i; }
                else if (c == '\\' && i + 1 < len) { ++i; word[w++] = line[i++]; }
                else if (isspace((unsigned char)c) || c == '|' || c == '<' || c == '>' || c == '&') break;
                else { word[w++] = c; ++i; }
            }
            if (w >= sizeof(word) - 1) break;
        }
        if (quote) {
            fprintf(stderr, "myshell: unmatched quote\n");
            free_tokens(tokens, n);
            return -1;
        }
        word[w] = '\0';
        if (w > 0) tokens[n++] = strdup(word);
    }
    tokens[n] = NULL;
    return n;
}

static void init_commands(Command *cmds) { memset(cmds, 0, sizeof(Command) * MAX_CMDS); }

static int parse_line(char **t, int nt, Command *cmds, int *ncmd, int *background) {
    int ci = 0;
    *ncmd = 0; *background = 0;
    init_commands(cmds);
    if (nt == 0) return 0;
    for (int i = 0; i < nt; ++i) {
        if (!strcmp(t[i], "&")) {
            if (i != nt - 1) { fprintf(stderr, "myshell: '&' must be the final token\n"); return -1; }
            *background = 1;
            continue;
        }
        if (!strcmp(t[i], "|")) {
            if (cmds[ci].argc == 0 || ci >= MAX_CMDS - 1) {
                fprintf(stderr, "myshell: invalid or excessive pipeline\n"); return -1;
            }
            ci++;
            continue;
        }
        if (!strcmp(t[i], "<") || !strcmp(t[i], ">") || !strcmp(t[i], ">>")) {
            int is_input = !strcmp(t[i], "<");
            int is_append = !strcmp(t[i], ">>");
            if (i + 1 >= nt || !strcmp(t[i + 1], "|") || !strcmp(t[i + 1], "&") ||
                !strcmp(t[i + 1], "<") || !strcmp(t[i + 1], ">") || !strcmp(t[i + 1], ">>")) {
                fprintf(stderr, "myshell: redirection requires a filename\n"); return -1;
            }
            char **slot = is_input ? &cmds[ci].input : &cmds[ci].output;
            if (*slot) { fprintf(stderr, "myshell: duplicate redirection\n"); return -1; }
            *slot = strdup(t[++i]);
            if (!is_input) cmds[ci].append = is_append;
            continue;
        }
        if (cmds[ci].argc >= MAX_ARGS - 1) { fprintf(stderr, "myshell: too many arguments\n"); return -1; }
        cmds[ci].argv[cmds[ci].argc++] = strdup(t[i]);
    }
    if (cmds[ci].argc == 0) { fprintf(stderr, "myshell: incomplete command\n"); return -1; }
    for (int k = 0; k <= ci; ++k) cmds[k].argv[cmds[k].argc] = NULL;
    *ncmd = ci + 1;
    return 0;
}

static void free_commands(Command *cmds, int ncmd) {
    for (int i = 0; i < ncmd; ++i) {
        for (int j = 0; j < cmds[i].argc; ++j) free(cmds[i].argv[j]);
        free(cmds[i].input); free(cmds[i].output);
    }
}

static int is_builtin(const char *s) {
    return s && (!strcmp(s, "cd") || !strcmp(s, "exit") || !strcmp(s, "jobs") ||
                 !strcmp(s, "fg") || !strcmp(s, "bg"));
}

static Job *find_job_id(int id) {
    for (int i = 0; i < MAX_JOBS; ++i) if (jobs[i].used && jobs[i].id == id) return &jobs[i];
    return NULL;
}
static Job *add_job(pid_t pgid, pid_t *pids, int count, const char *line, JobState state) {
    for (int i = 0; i < MAX_JOBS; ++i) if (!jobs[i].used) {
        Job *j = &jobs[i]; memset(j, 0, sizeof(*j));
        j->used = 1; j->id = next_job_id++; j->pgid = pgid; j->proc_count = count; j->state = state;
        snprintf(j->command, sizeof(j->command), "%s", line);
        for (int k = 0; k < count; ++k) { j->pids[k] = pids[k]; j->alive[k] = 1; }
        return j;
    }
    fprintf(stderr, "myshell: job table full; job %d is not tracked\n", (int)pgid);
    return NULL;
}
static int job_alive_count(Job *j) {
    int n = 0; for (int i = 0; i < j->proc_count; ++i) if (j->alive[i]) ++n; return n;
}
static int job_stopped_count(Job *j) {
    int n = 0; for (int i = 0; i < j->proc_count; ++i) if (j->alive[i] && j->stopped[i]) ++n; return n;
}
static void refresh_job_state(Job *j) {
    if (job_alive_count(j) == 0) j->state = JOB_DONE;
    else if (job_stopped_count(j) == job_alive_count(j)) j->state = JOB_STOPPED;
    else j->state = JOB_RUNNING;
}

/* Reap state changes for every process in every tracked job. */
static void update_jobs(void) {
    for (int i = 0; i < MAX_JOBS; ++i) {
        Job *j = &jobs[i];
        if (!j->used) continue;
        for (int k = 0; k < j->proc_count; ++k) {
            if (!j->alive[k]) continue;
            int status; pid_t r;
            do { r = waitpid(j->pids[k], &status, WNOHANG | WUNTRACED | WCONTINUED); }
            while (r < 0 && errno == EINTR);
            if (r == j->pids[k]) {
                if (WIFEXITED(status) || WIFSIGNALED(status)) { j->alive[k] = 0; j->stopped[k] = 0; }
                else if (WIFSTOPPED(status)) j->stopped[k] = 1;
                else if (WIFCONTINUED(status)) j->stopped[k] = 0;
            } else if (r < 0 && errno == ECHILD) {
                j->alive[k] = 0; j->stopped[k] = 0;
            }
        }
        refresh_job_state(j);
        if (j->state == JOB_DONE) {
            printf("[%d] Done  %s", j->id, j->command);
            if (!strchr(j->command, '\n')) printf("\n");
            j->used = 0;
        }
    }
}

static void print_jobs(void) {
    update_jobs();
    for (int i = 0; i < MAX_JOBS; ++i) if (jobs[i].used) {
        const char *state = jobs[i].state == JOB_STOPPED ? "Stopped" : "Running";
        printf("[%d] %-7s %s", jobs[i].id, state, jobs[i].command);
        if (!strchr(jobs[i].command, '\n')) printf("\n");
    }
}

static int parse_job_id(char *arg) {
    if (!arg) return -1;
    if (*arg == '%') ++arg;
    char *end = NULL; long v = strtol(arg, &end, 10);
    if (!*arg || *end || v <= 0 || v > 2147483647L) return -1;
    return (int)v;
}

static void give_terminal_to(pid_t pgid) {
    if (interactive) tcsetpgrp(STDIN_FILENO, pgid);
}
static void reclaim_terminal(void) {
    if (interactive) {
        tcsetpgrp(STDIN_FILENO, shell_pgid);
        tcgetattr(STDIN_FILENO, &shell_tmodes);
        tcsetattr(STDIN_FILENO, TCSADRAIN, &shell_tmodes);
    }
}

static void wait_for_job(Job *j, int announce_stop) {
    if (!j) return;
    give_terminal_to(j->pgid);
    while (job_alive_count(j) > 0 && job_stopped_count(j) < job_alive_count(j)) {
        int status; pid_t pid = waitpid(-j->pgid, &status, WUNTRACED);
        if (pid < 0) {
            if (errno == EINTR) continue;
            if (errno == ECHILD) break;
            perror("waitpid"); break;
        }
        for (int k = 0; k < j->proc_count; ++k) if (j->pids[k] == pid) {
            if (WIFEXITED(status) || WIFSIGNALED(status)) { j->alive[k] = 0; j->stopped[k] = 0; }
            else if (WIFSTOPPED(status)) j->stopped[k] = 1;
            break;
        }
    }
    refresh_job_state(j);
    reclaim_terminal();
    if (j->state == JOB_STOPPED) {
        if (announce_stop) printf("\n[%d] Stopped  %s", j->id, j->command);
    } else if (j->state == JOB_DONE) j->used = 0;
}

static int apply_redirections(Command *c) {
    if (c->input) {
        int fd = open(c->input, O_RDONLY);
        if (fd < 0) { perror(c->input); return -1; }
        if (dup2(fd, STDIN_FILENO) < 0) { perror("dup2 input"); close(fd); return -1; }
        close(fd);
    }
    if (c->output) {
        int flags = O_WRONLY | O_CREAT | (c->append ? O_APPEND : O_TRUNC);
        int fd = open(c->output, flags, 0666);
        if (fd < 0) { perror(c->output); return -1; }
        if (dup2(fd, STDOUT_FILENO) < 0) { perror("dup2 output"); close(fd); return -1; }
        close(fd);
    }
    return 0;
}

static void child_signal_defaults(void) {
    signal(SIGINT, SIG_DFL); signal(SIGQUIT, SIG_DFL); signal(SIGTSTP, SIG_DFL);
    signal(SIGTTIN, SIG_DFL); signal(SIGTTOU, SIG_DFL); signal(SIGCHLD, SIG_DFL);
}

static int run_builtin(Command *c, int in_child) {
    const char *name = c->argv[0];
    if (!strcmp(name, "cd")) {
        const char *dest = c->argc > 1 ? c->argv[1] : getenv("HOME");
        char expanded[MAX_LINE];
        if (c->argc > 2) {
            fprintf(stderr, "cd: too many arguments\n");
            return 1;
        }
        if (!dest) {
            fprintf(stderr, "cd: HOME is not set\n");
            return 1;
        }
        /* Expand ~ and ~/path for the common interactive cd use case. */
        if (dest[0] == '~' && (dest[1] == '/' || dest[1] == '\0')) {
            const char *home = getenv("HOME");
            if (!home) {
                fprintf(stderr, "cd: HOME is not set\n");
                return 1;
            }
            if (snprintf(expanded, sizeof(expanded), "%s%s", home,
                         dest + 1) >= (int)sizeof(expanded)) {
                fprintf(stderr, "cd: path too long\n");
                return 1;
            }
            dest = expanded;
        }
        if (chdir(dest) < 0) perror("cd");
        return 1;
    }
    if (!strcmp(name, "exit")) {
        if (in_child) return 1;
        exit(0);
    }
    if (!strcmp(name, "jobs")) { print_jobs(); return 1; }
    if (!strcmp(name, "fg") || !strcmp(name, "bg")) {
        int id = parse_job_id(c->argc > 1 ? c->argv[1] : NULL);
        if (id < 0) { fprintf(stderr, "%s: usage: %s %%job-number\n", name, name); return 1; }
        Job *j = find_job_id(id);
        if (!j) { fprintf(stderr, "%s: no such job: %%%d\n", name, id); return 1; }
        if (!strcmp(name, "bg")) {
            if (kill(-j->pgid, SIGCONT) < 0) perror("bg");
            else { for (int k = 0; k < j->proc_count; ++k) if (j->alive[k]) j->stopped[k] = 0; j->state = JOB_RUNNING; printf("[%d] %s", j->id, j->command); }
        } else {
            for (int k = 0; k < j->proc_count; ++k) if (j->alive[k]) j->stopped[k] = 0;
            if (kill(-j->pgid, SIGCONT) < 0 && errno != ESRCH) perror("fg");
            else { j->state = JOB_RUNNING; wait_for_job(j, 1); }
        }
        return 1;
    }
    return 0;
}

static void execute_pipeline(Command *cmds, int ncmd, int background, const char *line) {
    /* Parent-executed built-ins are required for cd, exit and job-control commands. */
    if (ncmd == 1 && !background && is_builtin(cmds[0].argv[0])) {
        int save_in = dup(STDIN_FILENO), save_out = dup(STDOUT_FILENO);
        if (save_in < 0 || save_out < 0) { perror("dup"); return; }
        if (apply_redirections(&cmds[0]) == 0) run_builtin(&cmds[0], 0);
        fflush(stdout);
        dup2(save_in, STDIN_FILENO); dup2(save_out, STDOUT_FILENO);
        close(save_in); close(save_out);
        return;
    }

    fflush(NULL);
    int pipes[MAX_CMDS - 1][2];
    for (int i = 0; i < ncmd - 1; ++i) {
        if (pipe(pipes[i]) < 0) {
            perror("pipe");
            for (int k = 0; k < i; ++k) { close(pipes[k][0]); close(pipes[k][1]); }
            return;
        }
    }

    pid_t pids[MAX_PROCS];
    pid_t pgid = 0;
    int started = 0;
    for (int i = 0; i < ncmd; ++i) {
        pid_t pid = fork();
        if (pid < 0) { perror("fork"); break; }
        if (pid == 0) {
            child_signal_defaults();
            pid_t child_pgid = pgid ? pgid : getpid();
            if (setpgid(0, child_pgid) < 0) { perror("setpgid child"); _exit(1); }
            if (i > 0 && dup2(pipes[i - 1][0], STDIN_FILENO) < 0) { perror("dup2 pipe input"); _exit(1); }
            if (i < ncmd - 1 && dup2(pipes[i][1], STDOUT_FILENO) < 0) { perror("dup2 pipe output"); _exit(1); }
            for (int k = 0; k < ncmd - 1; ++k) { close(pipes[k][0]); close(pipes[k][1]); }
            if (apply_redirections(&cmds[i]) < 0) _exit(1);
            if (is_builtin(cmds[i].argv[0])) { run_builtin(&cmds[i], 1); _exit(0); }
            execvp(cmds[i].argv[0], cmds[i].argv);
            fprintf(stderr, "myshell: %s: %s\n", cmds[i].argv[0], strerror(errno));
            _exit(errno == ENOENT ? 127 : 126);
        }
        if (pgid == 0) pgid = pid;
        if (setpgid(pid, pgid) < 0 && errno != EACCES && errno != ESRCH) perror("setpgid parent");
        pids[started++] = pid;
    }
    for (int k = 0; k < ncmd - 1; ++k) { close(pipes[k][0]); close(pipes[k][1]); }
    if (started == 0) return;

    Job *j = add_job(pgid, pids, started, line, JOB_RUNNING);
    if (!j) {
        /* Still wait for foreground children if the job table is full. */
        if (!background) {
            for (int i = 0; i < started; ++i) while (waitpid(pids[i], NULL, 0) < 0 && errno == EINTR) {}
        }
        return;
    }
    if (background) {
        printf("[%d] %d\n", j->id, (int)pgid);
    } else {
        wait_for_job(j, 1);
    }
}

static void setup_shell(void) {
    interactive = isatty(STDIN_FILENO);
    if (!interactive) return;
    while (tcgetpgrp(STDIN_FILENO) != (shell_pgid = getpgrp())) kill(-shell_pgid, SIGTTIN);
    signal(SIGINT, SIG_IGN); signal(SIGQUIT, SIG_IGN); signal(SIGTSTP, SIG_IGN);
    signal(SIGTTIN, SIG_IGN); signal(SIGTTOU, SIG_IGN);
    shell_pgid = getpid();
    if (setpgid(shell_pgid, shell_pgid) < 0 && errno != EACCES) perror("setpgid shell");
    tcsetpgrp(STDIN_FILENO, shell_pgid);
    tcgetattr(STDIN_FILENO, &shell_tmodes);
}

int main(void) {
    char *line = NULL;
    size_t capacity = 0;
    setup_shell();
    for (;;) {
        update_jobs();
        char cwd[1024];
        if (getcwd(cwd, sizeof(cwd))) printf("myshell:%s$ ", cwd);
        else printf("myshell$ ");
        fflush(stdout);
        ssize_t len = getline(&line, &capacity, stdin);
        if (len < 0) { if (feof(stdin)) printf("\n"); else perror("getline"); break; }
        char *tokens[MAX_TOKENS] = {0};
        int nt = tokenize(line, tokens);
        if (nt < 0) continue;
        if (nt == 0) { free_tokens(tokens, nt); continue; }
        Command cmds[MAX_CMDS]; int ncmd = 0, background = 0;
        if (parse_line(tokens, nt, cmds, &ncmd, &background) == 0 && ncmd > 0)
            execute_pipeline(cmds, ncmd, background, line);
        free_commands(cmds, ncmd);
        free_tokens(tokens, nt);
    }
    free(line);
    return 0;
}
