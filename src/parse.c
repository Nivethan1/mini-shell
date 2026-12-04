#include "parse.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

enum token_type { TOK_WORD, TOK_PIPE, TOK_IN, TOK_OUT, TOK_APPEND, TOK_AMP };

struct token {
    enum token_type type;
    char *text;                 /* only used for TOK_WORD */
};

static const char *token_name(enum token_type t)
{
    switch (t) {
    case TOK_PIPE:   return "|";
    case TOK_IN:     return "<";
    case TOK_OUT:    return ">";
    case TOK_APPEND: return ">>";
    case TOK_AMP:    return "&";
    default:         return "word";
    }
}

static int is_special(char c)
{
    return c == '|' || c == '<' || c == '>' || c == '&';
}

/* Split the line into tokens. Word text is copied into buf so quotes can be
 * removed. Returns the number of tokens, or -1 on error. */
static int tokenize(const char *line, char *buf, struct token *toks, int max_toks)
{
    const char *p = line;
    char *out = buf;
    int n = 0;

    while (*p) {
        if (isspace((unsigned char)*p)) {
            p++;
            continue;
        }
        if (n == max_toks) {
            fprintf(stderr, "mini-shell: too many arguments\n");
            return -1;
        }

        if (is_special(*p)) {
            if (*p == '|')
                toks[n].type = TOK_PIPE;
            else if (*p == '<')
                toks[n].type = TOK_IN;
            else if (*p == '&')
                toks[n].type = TOK_AMP;
            else if (p[1] == '>') {
                toks[n].type = TOK_APPEND;
                p++;
            } else
                toks[n].type = TOK_OUT;
            toks[n].text = NULL;
            p++;
            n++;
            continue;
        }

        /* A word: runs until whitespace or a special character outside quotes.
         * Quotes can appear mid-word, e.g. hello"  world" -> hello  world */
        toks[n].type = TOK_WORD;
        toks[n].text = out;
        while (*p && !isspace((unsigned char)*p) && !is_special(*p)) {
            if (*p == '\'' || *p == '"') {
                char quote = *p++;
                while (*p && *p != quote)
                    *out++ = *p++;
                if (*p != quote) {
                    fprintf(stderr, "mini-shell: unterminated %c quote\n", quote);
                    return -1;
                }
                p++;
            } else {
                *out++ = *p++;
            }
        }
        *out++ = '\0';
        n++;
    }
    return n;
}

int parse_line(const char *line, struct pipeline *pl)
{
    struct token toks[MAX_ARGS * 2];
    struct command *cmd;
    int ntoks, i;

    memset(pl, 0, sizeof(*pl));
    if (strlen(line) >= MAX_LINE) {
        fprintf(stderr, "mini-shell: line too long\n");
        return -1;
    }

    ntoks = tokenize(line, pl->buf, toks, MAX_ARGS * 2);
    if (ntoks < 0)
        return -1;
    if (ntoks == 0)
        return 1;

    pl->ncmds = 1;
    cmd = &pl->cmds[0];

    for (i = 0; i < ntoks; i++) {
        struct token *t = &toks[i];

        switch (t->type) {
        case TOK_WORD:
            if (cmd->argc == MAX_ARGS) {
                fprintf(stderr, "mini-shell: too many arguments\n");
                return -1;
            }
            cmd->argv[cmd->argc++] = t->text;
            break;

        case TOK_IN:
        case TOK_OUT:
        case TOK_APPEND:
            if (i + 1 >= ntoks || toks[i + 1].type != TOK_WORD) {
                fprintf(stderr, "mini-shell: expected a file name after '%s'\n",
                        token_name(t->type));
                return -1;
            }
            if (t->type == TOK_IN) {
                cmd->infile = toks[++i].text;
            } else {
                cmd->outfile = toks[++i].text;
                cmd->append = (t->type == TOK_APPEND);
            }
            break;

        case TOK_PIPE:
            if (cmd->argc == 0 || i + 1 >= ntoks) {
                fprintf(stderr, "mini-shell: syntax error near '|'\n");
                return -1;
            }
            if (pl->ncmds == MAX_CMDS) {
                fprintf(stderr, "mini-shell: too many commands in pipeline\n");
                return -1;
            }
            cmd = &pl->cmds[pl->ncmds++];
            break;

        case TOK_AMP:
            if (i != ntoks - 1) {
                fprintf(stderr, "mini-shell: '&' is only allowed at the end of a line\n");
                return -1;
            }
            pl->background = 1;
            break;
        }
    }

    /* catches lines like "> out" or "ls | &" where a command has no program */
    if (cmd->argc == 0) {
        fprintf(stderr, "mini-shell: missing command\n");
        return -1;
    }
    return 0;
}
