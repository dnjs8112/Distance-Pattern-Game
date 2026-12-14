#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <errno.h>

int main(void)
{
    pid_t pid, ret;
    int status;

    if (signal(SIGINT, SIG_IGN) == SIG_ERR) {
        perror("signal");
        return EXIT_FAILURE;
    }

    pid = fork();

    if (pid < 0) {
        perror("fork");
        return EXIT_FAILURE;
    }

    if (pid == 0) {

        if (signal(SIGINT, SIG_DFL) == SIG_ERR) {
            perror("signal");
            _exit(EXIT_FAILURE);
        }

        printf("Child: starting game (PID = %ld)\n", (long)getpid());

        fflush(stdout);

        execl("./distance_game", "distance_game", (char *)NULL);

        perror("execl");
        _exit(EXIT_FAILURE);
    }

    printf("Parent: waiting for child (PID = %ld)\n", (long)pid);

    fflush(stdout);

   ret = waitpid(pid, &status, 0);

    while (ret < 0 && errno == EINTR) {
        ret = waitpid(pid, &status, 0);
    }

    if (ret < 0) {
        perror("waitpid");
        return EXIT_FAILURE;
    }

    if (WIFEXITED(status)) {

        int exit_code;

        exit_code = WEXITSTATUS(status);
        printf("Game exit code: %d\n", exit_code);
        return exit_code;
    }

    return EXIT_FAILURE;
}