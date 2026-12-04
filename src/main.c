#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "execute.h"
#include "parse.h"

int main(void)
{
    char line[MAX_LINE + 1];
    struct pipeline pl;
    int interactive = isatty(STDIN_FILENO);

    for (;;) {
        if (interactive) {
            printf("mini-shell> ");
            fflush(stdout);
        }

        if (fgets(line, sizeof(line), stdin) == NULL)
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

        run_pipeline(&pl);
        if (shell_should_exit())
            return shell_exit_code();
    }

    if (interactive)
        printf("\n");
    return 0;
}
