#include "chat.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define HISTORY "history.tsv"

typedef struct {
    pid_t pid;                 /* 0 означает свободное место */
    char name[MAX_NAME + 1];
    int fd;                    /* запись в личный FIFO */
} User;

static User users[MAX_USERS];

static User *find_name(const char *name)
{
    for (int i = 0; i < MAX_USERS; i++)
        if (users[i].pid && strcmp(users[i].name, name) == 0)
            return &users[i];
    return NULL;
}

static void logout(User *user)
{
    char path[PATH_SIZE];
    pipe_path(path, user->pid);
    close(user->fd);
    unlink(path);
    user->pid = 0;
}

/* Ответ — обычная строка, которую клиент сразу выводит на экран. */
static int reply(int fd, const char *format, ...)
{
    char line[MAX_LINE + 256];
    va_list args;
    va_start(args, format);
    int n = vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (n < 0 || (size_t)n >= sizeof(line))
        return 0;

    return send_packet(fd, line, (size_t)n);
}

static void login(pid_t pid, const char *name)
{
    char path[PATH_SIZE];
    pipe_path(path, pid);
    int fd = open(path, O_WRONLY | O_NONBLOCK | O_NOFOLLOW);
    struct stat info;
    if (fd < 0)
        return;
    if (fstat(fd, &info) == -1 || !S_ISFIFO(info.st_mode)) {
        close(fd);
        return;
    }

    if (!valid_name(name)) {
        reply(fd, "Ошибка: недопустимый логин.\n");
    } else if (find_name(name)) {
        reply(fd, "Ошибка: логин занят.\n");
    } else {
        for (int i = 0; i < MAX_USERS; i++) {
            if (users[i].pid == 0) {
                users[i].pid = pid;
                users[i].fd = fd;
                strcpy(users[i].name, name);  /* длина проверена в valid_name */
                reply(fd, "OK Вход выполнен: %s\n", name);
                return;
            }
        }
        reply(fd, "Ошибка: сервер заполнен.\n");
    }
    close(fd);
}

static void message(User *from, const char *to, const char *text)
{
    time_t now = time(NULL);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", localtime(&now));

    /* Сначала сохраняем сообщение. Проверяем и запись, и сброс буфера при закрытии. */
    FILE *file = fopen(HISTORY, "a");
    if (!file) {
        reply(from->fd, "Ошибка: история недоступна.\n");
        return;
    }
    int written = fprintf(file, "%s\t%s\t%s\t%s\n", stamp, from->name, to, text);
    if (fclose(file) != 0 || written < 0) {
        reply(from->fd, "Ошибка записи истории.\n");
        return;
    }

    User *dest = find_name(to);
    if (dest && reply(dest->fd, "[%s] %s -> %s: %s\n", stamp, from->name, to, text))
        reply(from->fd, "Отправлено: %s\n", to);
    else
        reply(from->fd, "Сохранено в истории. %s сейчас недоступен.\n", to);
}

/* Для /history фильтр пуст. Звёздочка означает всех собеседников. */
static void history(User *user, const char *peer, const char *query)
{
    FILE *file = fopen(HISTORY, "r");
    if (!file) {
        if (errno == ENOENT)
            reply(user->fd, "Найдено: 0\n");
        else
            reply(user->fd, "Ошибка чтения истории.\n");
        return;
    }

    int count = 0;
    char line[MAX_LINE + 128];
    while (running && fgets(line, sizeof(line), file)) {
        char *stamp = strtok(line, "\t");
        char *from = strtok(NULL, "\t");
        char *to = strtok(NULL, "\t");
        char *text = strtok(NULL, "\n");
        if (!stamp || !from || !to || !text)
            continue;

        const char *other;
        if (strcmp(user->name, from) == 0)
            other = to;
        else if (strcmp(user->name, to) == 0)
            other = from;
        else
            continue;  /* Это чужой диалог. */

        if (strcmp(peer, "*") != 0 && strcmp(peer, other) != 0)
            continue;
        if (!strstr(text, query))
            continue;

        if (!reply(user->fd, "[%s] %s -> %s: %s\n", stamp, from, to, text)) {
            fclose(file);
            logout(user);
            return;
        }
        count++;
    }
    if (ferror(file))
        reply(user->fd, "Ошибка чтения истории.\n");
    else
        reply(user->fd, "Найдено: %d\n", count);
    fclose(file);
}

static void handle(Request *req)
{
    User *user = NULL;
    for (int i = 0; i < MAX_USERS; i++) {
        if (users[i].pid == req->pid)
            user = &users[i];
    }

    req->line[MAX_LINE - 1] = '\0';
    if (strpbrk(req->line, "\t\r\n")) {
        if (user)
            reply(user->fd, "Введите одну строку без табуляции.\n");
        return;
    }

    char *cmd = strtok(req->line, " ");
    char *peer = strtok(NULL, " ");
    char *text = strtok(NULL, "");  /* остаток строки вместе с пробелами */
    if (text) {
        text += strspn(text, " ");
        if (!*text)
            text = NULL;
    }
    if (!cmd)
        return;
    if (!user) {
        if (strcmp(cmd, "/login") == 0 && !text)
            login(req->pid, peer);
        return;
    }

    int all = peer && strcmp(peer, "*") == 0;
    if (strcmp(cmd, "/quit") == 0) {
        logout(user);
    } else if (strcmp(cmd, "/msg") == 0 && valid_name(peer) && text) {
        message(user, peer, text);
    } else if (strcmp(cmd, "/history") == 0 && (valid_name(peer) || all) && !text) {
        history(user, peer, "");
    } else if (strcmp(cmd, "/search") == 0 && (valid_name(peer) || all) && text) {
        history(user, peer, text);
    } else {
        reply(user->fd, "Неверная команда. Введите /help.\n");
    }
}

int main(void)
{
    setup();
    char path[PATH_SIZE];
    pipe_path(path, 0);
    if (mkfifo(path, 0600) == -1 && errno != EEXIST) {
        perror("mkfifo");
        return 1;
    }

    /* O_RDWR не даёт read получить EOF, когда от сервера ушли все клиенты. */
    int fd = open(path, O_RDWR | O_NOFOLLOW);
    struct stat info;
    if (fd < 0 || fstat(fd, &info) == -1 || !S_ISFIFO(info.st_mode)) {
        fprintf(stderr, "Не удалось открыть серверный FIFO.\n");
        return 1;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) == -1) {
        fprintf(stderr, "Сервер уже запущен.\n");
        return 1;
    }
    printf("Сервер запущен. Канал %s\n", path);
    fflush(stdout);

    struct pollfd input = {fd, POLLIN, 0};
    while (running) {
        int ready = poll(&input, 1, 1000);
        if (ready < 0 && errno != EINTR) {
            perror("poll");
            break;
        }
        /* Если клиент аварийно закрылся, у его канала больше нет читателя. */
        for (int i = 0; i < MAX_USERS; i++) {
            if (users[i].pid) {
                struct pollfd out = {users[i].fd, 0, 0};
                if (poll(&out, 1, 0) > 0 && (out.revents & POLLERR))
                    logout(&users[i]);
            }
        }
        if (ready > 0) {
            Request req;
            if (read(fd, &req, sizeof(req)) == sizeof(req) && req.pid > 0)
                handle(&req);
        }
    }

    for (int i = 0; i < MAX_USERS; i++)
        if (users[i].pid)
            logout(&users[i]);
    unlink(path);
    close(fd);
    return 0;
}
