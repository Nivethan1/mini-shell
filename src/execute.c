#include "execute.h"

#include <errno.h>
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

int run_pipeline(struct pipeline *pl)
{
    struct command *cmd = &pl->cmds[0];
    int status;
    pid_t pid;

    if (run_builtin(cmd, &status)) {
        last_status = status;
        return status;
    }

    pid = fork();
    if (pid < 0) {
        perror("fork");
        return last_status = 1;
    }
    if (pid == 0) {
        execvp(cmd->argv[0], cmd->argv);
        /* only reached if exec failed */
        fprintf(stderr, "mini-shell: %s: %s\n", cmd->argv[0],
                errno == ENOENT ? "command not found" : strerror(errno));
        _exit(errno == ENOENT ? 127 : 126);
    }

    if (waitpid(pid, &status, 0) < 0) {
        perror("waitpid");
        return last_status = 1;
    }
    last_status = decode_status(status);
    return last_status;
}
