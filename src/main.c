#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "execute.h"
#include "parse.h"

#define PROMPT "mini-shell> "

static volatile sig_atomic_t at_prompt = 0;

/* Ctrl-C should kill the running command, not the shell. The shell just
 * moves to a fresh line (and redraws the prompt if it was waiting for input).
 * Only write() is used because printf isn't safe inside a signal handler. */
static void handle_sigint(int sig)
{
    (void)sig;
    if (at_prompt)
        write(STDOUT_FILENO, "\n" PROMPT, strlen("\n" PROMPT));
    else
        write(STDOUT_FILENO, "\n", 1);
}

int main(void)
{
    char line[MAX_LINE + 1];
    struct pipeline pl;
    int interactive = isatty(STDIN_FILENO);
    struct sigaction sa;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_sigint;
    sa.sa_flags = SA_RESTART;   /* let fgets/waitpid continue after the handler */
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);

    shell_init_pwd();

    for (;;) {
        reap_background();

        if (interactive) {
            printf(PROMPT);
            fflush(stdout);
        }

        at_prompt = 1;
        char *got = fgets(line, sizeof(line), stdin);
        at_prompt = 0;
        if (got == NULL)
            break;                              /* EOF (Ctrl-D) */

        if (strchr(line, '\n') == NULL && !feof(stdin)) {
            /* line didn't fit: throw away the rest instead of running it */
            int c;
            while ((c = getchar()) != '\n' && c != EOF)
                ;
            fprintf(stderr, "mini-shell: line too long (max %d characters)\n", MAX_LINE - 1);
            continue;
        }
        line[strcspn(line, "\n")] = '\0';
        if (parse_line(line, &pl) != 0)
            continue;                           /* empty line or syntax error */

        fflush(stdout);                         /* don't let children inherit unflushed output */
        run_pipeline(&pl);
        if (shell_should_exit())
            return shell_exit_code();
    }

    if (interactive)
        printf("\n");
    return 0;
}
