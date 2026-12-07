#include "execute.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static int should_exit = 0;
static int exit_code = 0;
static int last_status = 0;

int shell_should_exit(void) { return should_exit; }
int shell_exit_code(void) { return exit_code; }

/* Copy src into dst. Returns -1 instead of truncating. */
static int copy_path(char *dst, size_t size, const char *src)
{
    size_t len = strlen(src);
    if (len + 1 > size)
        return -1;
    memcpy(dst, src, len + 1);
    return 0;
}

/* Whether path is an absolute path to the current directory. */
static int is_current_dir(const char *path)
{
    struct stat a, b;
    return path != NULL && path[0] == '/' && stat(path, &a) == 0 &&
           stat(".", &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

void shell_init_pwd(void)
{
    char buf[PATH_MAX];
    if (!is_current_dir(getenv("PWD")) && getcwd(buf, sizeof(buf)) != NULL)
        setenv("PWD", buf, 1);
}

/* Resolve "." and ".." in an absolute path by name, the way cd does by
 * default (cd -L): from /tmp, where /tmp links to /private/tmp, ".." is "/".
 * Returns -1 if the result doesn't fit in out. */
static int resolve_dots(const char *path, char *out, size_t size)
{
    size_t len = 0;
    const char *p = path;

    while (*p != '\0') {
        const char *end;
        size_t n;

        while (*p == '/')
            p++;
        if (*p == '\0')
            break;
        end = strchr(p, '/');
        if (end == NULL)
            end = p + strlen(p);
        n = (size_t)(end - p);

        if (n == 2 && p[0] == '.' && p[1] == '.') {
            while (len > 0 && out[len - 1] != '/')
                len--;
            if (len > 0)
                len--;                  /* drop the slash before it too */
        } else if (!(n == 1 && p[0] == '.')) {
            if (len + 1 + n + 1 > size)
                return -1;
            out[len++] = '/';
            memcpy(out + len, p, n);
            len += n;
        }
        p = end;
    }
    if (len == 0)
        out[len++] = '/';
    out[len] = '\0';
    return 0;
}

/* cd [dir | -]: changes directory and keeps $PWD and $OLDPWD up to date, so
 * programs started afterwards (and `cd -`) know where the shell is. */
static int builtin_cd(struct command *cmd)
{
    const char *arg = cmd->argc > 1 ? cmd->argv[1] : getenv("HOME");
    char old[PATH_MAX], joined[2 * PATH_MAX], target[PATH_MAX];
    const char *pwd = getenv("PWD");
    int print_dir = 0, logical = 0;

    if (cmd->argc > 1 && strcmp(arg, "-") == 0) {
        arg = getenv("OLDPWD");
        if (arg == NULL) {
            fprintf(stderr, "cd: OLDPWD not set\n");
            return 1;
        }
        print_dir = 1;                  /* like other shells, cd - says where it went */
    } else if (arg == NULL) {
        fprintf(stderr, "cd: HOME not set\n");
        return 1;
    }

    /* Where we are now: the logical $PWD if it's still accurate. */
    if (!(is_current_dir(pwd) && copy_path(old, sizeof(old), pwd) == 0) &&
        getcwd(old, sizeof(old)) == NULL)
        old[0] = '\0';

    /* Build an absolute path from the current logical directory, then resolve
     * . and .. by name. If that isn't possible, use the argument as given. */
    if (arg[0] == '/') {
        logical = copy_path(joined, sizeof(joined), arg) == 0;
    } else if (old[0] == '/' && strlen(old) + 1 + strlen(arg) + 1 <= sizeof(joined)) {
        strcpy(joined, old);
        strcat(joined, "/");
        strcat(joined, arg);
        logical = 1;
    }
    if (logical)
        logical = resolve_dots(joined, target, sizeof(target)) == 0;

    if (!logical || chdir(target) != 0) {
        /* e.g. "x/.." where x isn't a directory: fall back to the physical path */
        if (chdir(arg) != 0) {
            fprintf(stderr, "cd: %s: %s\n", arg, strerror(errno));
            return 1;
        }
        logical = 0;
    }

    if (old[0] != '\0')
        setenv("OLDPWD", old, 1);
    if (logical)
        setenv("PWD", target, 1);
    else if (getcwd(target, sizeof(target)) != NULL)
        setenv("PWD", target, 1);
    else
        unsetenv("PWD");

    if (print_dir) {
        printf("%s\n", getenv("PWD") != NULL ? getenv("PWD") : arg);
        fflush(stdout);
    }
    return 0;
}

/* pwd [-L | -P]: the logical directory by default, -P resolves symlinks. */
static int builtin_pwd(struct command *cmd)
{
    const char *pwd = getenv("PWD");
    char buf[PATH_MAX];
    int physical = cmd->argc > 1 && strcmp(cmd->argv[1], "-P") == 0;

    if (cmd->argc > 1 && !physical && strcmp(cmd->argv[1], "-L") != 0) {
        fprintf(stderr, "pwd: %s: invalid option\n", cmd->argv[1]);
        return 2;
    }
    if (!physical && is_current_dir(pwd)) {
        printf("%s\n", pwd);
    } else if (getcwd(buf, sizeof(buf)) != NULL) {
        printf("%s\n", buf);
    } else {
        fprintf(stderr, "pwd: %s\n", strerror(errno));
        return 1;
    }
    fflush(stdout);
    return 0;
}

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
        *status = builtin_cd(cmd);
        return 1;
    }
    /* Built-ins don't handle < and >, so a redirected pwd runs /bin/pwd
     * instead (it reads the same $PWD). */
    if (strcmp(name, "pwd") == 0 && cmd->infile == NULL && cmd->outfile == NULL) {
        *status = builtin_pwd(cmd);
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
