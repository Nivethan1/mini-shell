#include "execute.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int should_exit = 0;
static int exit_code = 0;
static int last_status = 0;

int shell_should_exit(void) { return should_exit; }
int shell_exit_code(void) { return exit_code; }

/* Built-ins have to run inside the shell process itself: a cd in a child
 * process would only change the child's directory. */
static int run_builtin(struct command *cmd, int *status)
{
    const char *name = cmd->argv[0];

    if (strcmp(name, "exit") == 0) {
        should_exit = 1;
        exit_code = cmd->argc > 1 ? atoi(cmd->argv[1]) : last_status;
        *status = exit_code;
        return 1;
    }
    if (strcmp(name, "cd") == 0) {
        const char *dir = cmd->argc > 1 ? cmd->argv[1] : getenv("HOME");
        if (dir == NULL) {
            fprintf(stderr, "cd: HOME not set\n");
            *status = 1;
        } else if (chdir(dir) != 0) {
            fprintf(stderr, "cd: %s: %s\n", dir, strerror(errno));
            *status = 1;
        } else {
            *status = 0;
        }
        return 1;
    }
    return 0;
}

/* Convert a waitpid status into a shell-style exit code. */
static int decode_status(int wstatus)
{
    if (WIFEXITED(wstatus))
        return WEXITSTATUS(wstatus);
    if (WIFSIGNALED(wstatus))
        return 128 + WTERMSIG(wstatus);
    return 1;
}

/* Point stdin/stdout at the files named in < and > / >>.
 * Runs in the child, so it only affects that one command. */
static int apply_redirects(struct command *cmd)
{
    int fd;

    if (cmd->infile) {
        fd = open(cmd->infile, O_RDONLY);
        if (fd < 0) {
            fprintf(stderr, "mini-shell: %s: %s\n", cmd->infile, strerror(errno));
            return -1;
        }
        dup2(fd, STDIN_FILENO);
        close(fd);
    }
    if (cmd->outfile) {
        int flags = O_WRONLY | O_CREAT | (cmd->append ? O_APPEND : O_TRUNC);
        fd = open(cmd->outfile, flags, 0644);
        if (fd < 0) {
            fprintf(stderr, "mini-shell: %s: %s\n", cmd->outfile, strerror(errno));
            return -1;
        }
        dup2(fd, STDOUT_FILENO);
        close(fd);
    }
    return 0;
}

/* Runs in the child after fork: wire up the pipe ends, apply redirects, exec. */
static void exec_child(struct command *cmd, int in_fd, int out_fd, int unused_fd,
                       int background, pid_t pgid)
{
    /* the shell catches Ctrl-C; commands it runs should be killed by it */
    signal(SIGINT, SIG_DFL);

    if (background) {
        /* own process group, so Ctrl-C typed at the terminal doesn't reach it */
        setpgid(0, pgid);
        /* a background job shouldn't read from the terminal */
        if (in_fd == STDIN_FILENO && cmd->infile == NULL) {
            int devnull = open("/dev/null", O_RDONLY);
            if (devnull >= 0) {
                dup2(devnull, STDIN_FILENO);
                close(devnull);
            }
        }
    }

    if (in_fd != STDIN_FILENO) {
        dup2(in_fd, STDIN_FILENO);
        close(in_fd);
    }
    if (out_fd != STDOUT_FILENO) {
        dup2(out_fd, STDOUT_FILENO);
        close(out_fd);
    }
    /* the read end of this command's own output pipe belongs to the next
     * command; if the child kept it open, the pipe would never see EOF */
    if (unused_fd >= 0)
        close(unused_fd);

    /* redirects come after the pipe setup so "cmd > file" in the middle of a
     * pipeline overrides the pipe, the same as in bash */
    if (apply_redirects(cmd) != 0)
        _exit(1);

    execvp(cmd->argv[0], cmd->argv);
    /* only reached if exec failed */
    fprintf(stderr, "mini-shell: %s: %s\n", cmd->argv[0],
            errno == ENOENT ? "command not found" : strerror(errno));
    _exit(errno == ENOENT ? 127 : 126);
}

int run_pipeline(struct pipeline *pl)
{
    pid_t pids[MAX_CMDS];
    int in_fd = STDIN_FILENO;   /* where the next command reads from */
    int status, i;

    /* built-ins only run on their own, not as part of a pipeline */
    if (pl->ncmds == 1 && run_builtin(&pl->cmds[0], &status)) {
        last_status = status;
        return status;
    }

    for (i = 0; i < pl->ncmds; i++) {
        int fds[2] = { -1, -1 };
        int out_fd = STDOUT_FILENO;

        if (i < pl->ncmds - 1) {
            if (pipe(fds) < 0) {
                perror("pipe");
                break;
            }
            out_fd = fds[1];
        }

        pids[i] = fork();
        if (pids[i] < 0) {
            perror("fork");
            if (fds[0] >= 0) {
                close(fds[0]);
                close(fds[1]);
            }
            break;
        }
        if (pids[i] == 0)
            exec_child(&pl->cmds[i], in_fd, out_fd, fds[0], pl->background,
                       i == 0 ? 0 : pids[0]);
        if (pl->background)
            setpgid(pids[i], pids[0]);  /* also set here in case the child hasn't run yet */

        /* parent: close the ends it handed to the child, keep the read end
         * for the next command */
        if (in_fd != STDIN_FILENO)
            close(in_fd);
        if (out_fd != STDOUT_FILENO)
            close(out_fd);
        in_fd = fds[0];
    }
    if (in_fd != STDIN_FILENO && in_fd >= 0)
        close(in_fd);           /* only happens if the loop stopped early */

    if (pl->background) {
        if (i > 0)
            printf("[%d]\n", (int)pids[i - 1]);
        /* reaped later by reap_background() */
        return last_status = 0;
    }

    /* wait for every command that started; the pipeline's status is the
     * status of the last command, like bash */
    status = 1;
    for (int j = 0; j < i; j++) {
        int wstatus;
        pid_t r;
        /* retry if a signal (e.g. Ctrl-C) interrupts the wait */
        do {
            r = waitpid(pids[j], &wstatus, 0);
        } while (r < 0 && errno == EINTR);
        if (r < 0) {
            perror("waitpid");
            continue;
        }
        if (j == pl->ncmds - 1)
            status = decode_status(wstatus);
    }
    last_status = status;
    return status;
}

void reap_background(void)
{
    int wstatus;
    pid_t pid;

    /* WNOHANG: collect any finished jobs without blocking. Foreground
     * commands have already been waited for, so only background ones show up. */
    while ((pid = waitpid(-1, &wstatus, WNOHANG)) > 0)
        printf("[%d] done (exit %d)\n", (int)pid, decode_status(wstatus));
}
