#include "chat.h"
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

volatile sig_atomic_t running = 1;
static char directory[64];

static void stop(int signal_number)
{
    (void)signal_number;
    running = 0;
}

void setup(void)
{
    struct sigaction action = {0};
    action.sa_handler = stop;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    signal(SIGPIPE, SIG_IGN);  /* При отключении собеседника write вернёт ошибку. */

    umask(0077);
    snprintf(directory, sizeof(directory), "/tmp/chat25-%lu", (unsigned long)getuid());
    if (mkdir(directory, 0700) == -1 && errno != EEXIST) {
        perror("mkdir");
        exit(1);
    }

    struct stat info;
    if (lstat(directory, &info) == -1 || !S_ISDIR(info.st_mode) ||
        info.st_uid != getuid() || (info.st_mode & 0077) != 0) {
        fprintf(stderr, "Проверьте владельца и права каталога %s\n", directory);
        exit(1);
    }
}

/* Нулевой номер обозначает общий канал сервера. */
void pipe_path(char *path, pid_t pid)
{
    snprintf(path, PATH_SIZE, "%s/%ld.fifo", directory, (long)pid);
}

int valid_name(const char *name)
{
    const char *allowed = "abcdefghijklmnopqrstuvwxyz"
                          "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
    return name && name[0] && strlen(name) <= MAX_NAME &&
           strspn(name, allowed) == strlen(name);
}

/* Не делим запись между вызовами write, чтобы запросы не перемешивались.
   Если канал заполнен, даём читателю до секунды на освобождение места. */
int send_packet(int fd, const void *data, size_t size)
{
    while (running) {
        ssize_t sent = write(fd, data, size);
        if (sent >= 0)
            return (size_t)sent == size;
        if (errno != EAGAIN)
            return 0;

        /* За освободившееся место могут конкурировать сразу два клиента. */
        struct pollfd out = {fd, POLLOUT, 0};
        if (poll(&out, 1, 1000) <= 0)
            return 0;
    }
    return 0;
}
