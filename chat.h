#ifndef CHAT_H
#define CHAT_H

#include <limits.h>
#include <signal.h>
#include <sys/types.h>

#define MAX_USERS 32
#define MAX_NAME 24
#define MAX_LINE 512
#define PATH_SIZE 128

/* Один запрос записывается целиком, даже если клиентов несколько. */
typedef struct {
    pid_t pid;
    char line[MAX_LINE];
} Request;

_Static_assert(sizeof(Request) <= PIPE_BUF, "Request is too large for FIFO");

extern volatile sig_atomic_t running;
void setup(void);
void pipe_path(char *path, pid_t pid);
int valid_name(const char *name);
int send_packet(int fd, const void *data, size_t size);

#endif
