/* Expose POSIX.1-2008 APIs (sigaction, dup2, waitpid) when compiling with -std=c11 */
#define _POSIX_C_SOURCE 200809L



#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_LINE 1024
#define MAX_ARGS 64

/* Use POSIX sigaction instead of legacy signal() for consistent behavior across Unix systems */
static void set_sigint_action(void (*handler)(int)) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handler;
    /* Don't block extra signals; passing NULL for oldact discards the previous config */
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGINT, &sa, NULL) == -1) {
        perror("myshell sigaction");
    }
}

/* cd must run via chdir() in the shell itself; a forked child wouldn't change the parent's cwd */
static int builtin_cd(char **args) {
    const char *target = args[1];
    if (target == NULL) {
        target = getenv("HOME");
        if (target == NULL) {
            fprintf(stderr, "myshell: HOME not set\n");
            return 1;
        }
    }
    if (chdir(target) != 0) {
        perror("myshell cd");
    }
    return 1;
}

static int builtin_pwd(char **args) {
    (void)args;
    char cwd[1024];
    if (getcwd(cwd, sizeof(cwd)) != NULL) {
        printf("%s\n", cwd);
    } else {
        perror("myshell pwd");
    }
    return 1;
}

static int builtin_help(char **args) {
    (void)args;
    printf("myshell - mini Unix shell\n");
    printf("Built-ins: cd [dir], pwd, help, exit\n");
    printf("Features: external commands, '<' / '>' redirection, single pipe '|'\n");
    return 1;
}

static int builtin_exit(char **args) {
    (void)args;
    return 0;
}

static int execute_builtin(char **args) {
    if (args[0] == NULL) {
        return 1;
    }
    if (strcmp(args[0], "cd") == 0) return builtin_cd(args);
    if (strcmp(args[0], "pwd") == 0) return builtin_pwd(args);
    if (strcmp(args[0], "help") == 0) return builtin_help(args);
    if (strcmp(args[0], "exit") == 0) return builtin_exit(args);
    return -1;
}

/* Wire fd 0/1 inside the child so programs like grep or wc read/write files transparently */
static void redirect_file(const char *path, int flags, int target_fd) {
    int fd = open(path, flags, 0644);
    if (fd == -1) {
        perror("myshell open");
        exit(EXIT_FAILURE);
    }
    dup2(fd, target_fd);
    close(fd);
}

static void setup_redirections(char **args) {
    int out = 0;
    for (int i = 0; args[i] != NULL; i++) {
        if (strcmp(args[i], ">") == 0) {
            if (args[i + 1] == NULL) {
                fprintf(stderr, "myshell: expected filename after '>'\n");
                exit(EXIT_FAILURE);
            }
            redirect_file(args[i + 1], O_WRONLY | O_CREAT | O_TRUNC, STDOUT_FILENO);
            i++;
        } else if (strcmp(args[i], "<") == 0) {
            if (args[i + 1] == NULL) {
                fprintf(stderr, "myshell: expected filename after '<'\n");
                exit(EXIT_FAILURE);
            }
            redirect_file(args[i + 1], O_RDONLY, STDIN_FILENO);
            i++;
        } else {
            /* Compact real arguments so execvp never receives '<', '>', or filenames */
            args[out++] = args[i];
        }
    }
    args[out] = NULL;
}

static int execute_external(char **args) {
    pid_t pid = fork();
    int status;

    if (pid == 0) {
        /* pid == 0 marks the child branch; restore SIGINT so Ctrl+C kills this command */
        set_sigint_action(SIG_DFL);
        setup_redirections(args);

        if (args[0] == NULL) {
            exit(EXIT_SUCCESS);
        }
        if (execvp(args[0], args) == -1) {
            perror("myshell");
        }
        exit(EXIT_FAILURE);
    } else if (pid < 0) {
        perror("myshell fork");
    } else {
        /* Parent and child run concurrently after fork(); wait here until child terminates */
        do {
            waitpid(pid, &status, WUNTRACED);
        } while (!WIFEXITED(status) && !WIFSIGNALED(status));
    }

    return 1;
}

static pid_t spawn_pipe_child(char **args, int pipefd[2], int keep_fd, int target_fd) {
    pid_t pid = fork();
    if (pid == 0) {
        set_sigint_action(SIG_DFL);
        dup2(keep_fd, target_fd);
        close(pipefd[0]);
        close(pipefd[1]);
        setup_redirections(args);

        if (args[0] != NULL && execvp(args[0], args) == -1) {
            perror("myshell");
        }
        exit(EXIT_FAILURE);
    }
    if (pid < 0) {
        perror("myshell fork");
    }
    return pid;
}

static int execute_piped(char **args1, char **args2) {
    int pipefd[2]; /* pipefd[0] = read end, pipefd[1] = write end */

    if (pipe(pipefd) == -1) {
        perror("myshell pipe");
        return 1;
    }

    pid_t pid1 = spawn_pipe_child(args1, pipefd, pipefd[1], STDOUT_FILENO);
    if (pid1 < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return 1;
    }

    pid_t pid2 = spawn_pipe_child(args2, pipefd, pipefd[0], STDIN_FILENO);

    /* Parent must close write end too, otherwise cmd2 blocks forever waiting for EOF */
    close(pipefd[0]);
    close(pipefd[1]);

    waitpid(pid1, NULL, 0);
    if (pid2 > 0) {
        waitpid(pid2, NULL, 0);
    }

    return 1;
}

static void parse_line(char *line, char **args) {
    int i = 0;
    char *token = strtok(line, " \t\r\n\a");
    while (token != NULL && i < MAX_ARGS - 1) {
        args[i++] = token;
        token = strtok(NULL, " \t\r\n\a");
    }
    args[i] = NULL;
}

static int process_command(char *line) {
    char *pipe_pos = strchr(line, '|');

    if (pipe_pos != NULL) {
        *pipe_pos = '\0';
        char *args1[MAX_ARGS];
        char *args2[MAX_ARGS];

        parse_line(line, args1);
        parse_line(pipe_pos + 1, args2);

        if (args1[0] != NULL && args2[0] != NULL) {
            return execute_piped(args1, args2);
        }
        fprintf(stderr, "myshell: invalid pipe usage\n");
        return 1;
    }

    char *args[MAX_ARGS];
    parse_line(line, args);

    if (args[0] == NULL) {
        return 1;
    }

    int builtin_status = execute_builtin(args);
    if (builtin_status != -1) {
        return builtin_status;
    }
    return execute_external(args);
}

int main(void) {
    char line[MAX_LINE];
    int status = 1;

    /* Ignore Ctrl+C in the shell; terminal driver still sends SIGINT to foreground children */
    set_sigint_action(SIG_IGN);

    printf("Welcome to myshell! Type 'help' for built-in commands.\n");

    while (status) {
        printf("myshell> ");
        fflush(stdout);

        if (fgets(line, MAX_LINE, stdin) == NULL) {
            printf("\n");
            break;
        }

        status = process_command(line);
    }

    return 0;
}
