#include "chat.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void help(void)
{
    puts("/msg bob Привет!    отправить сообщение");
    puts("/history bob        показать переписку с bob");
    puts("/search bob текст   найти текст в переписке с bob");
    puts("/search * текст     найти текст во всех своих диалогах");
    puts("/help               показать команды");
    puts("/quit               выйти");
}

static int send_request(int server, const char *line)
{
    Request req = {0};
    req.pid = getpid();
    snprintf(req.line, sizeof(req.line), "%s", line);
    if (!send_packet(server, &req, sizeof(req))) {
        perror("Не удалось передать запрос");
        return 0;
    }
    return 1;
}

static int chat(int server, int inbox, const char *name)
{
    char line[MAX_LINE + 1];
    snprintf(line, sizeof(line), "/login %s", name);
    if (!send_request(server, line))
        return 1;

    /* Ввод команд включаем только после подтверждения логина. */
    struct pollfd input[2] = {{inbox, POLLIN, 0}, {-1, POLLIN, 0}};
    int connected = 0;
    int quitting = 0;

    while (running) {
        int ready = poll(input, 2, connected ? -1 : 5000);
        if (ready == -1 && errno == EINTR)
            continue;
        if (ready <= 0) {
            fprintf(stderr, "Нет ответа от сервера.\n");
            return 1;
        }

        if (input[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            char answer[4096];
            ssize_t n = read(inbox, answer, sizeof(answer));
            if (n <= 0) {
                if (!quitting)
                    puts("Сервер закрыл соединение.");
                return !quitting;
            }
            fwrite(answer, 1, (size_t)n, stdout);
            if (!connected) {
                if (n < 3 || memcmp(answer, "OK ", 3) != 0)
                    return 1;
                connected = 1;
                input[1].fd = STDIN_FILENO;
                puts("Для списка команд введите /help.");
            }
        }

        if (input[1].revents & (POLLIN | POLLHUP)) {
            if (!fgets(line, sizeof(line), stdin))
                strcpy(line, "/quit");
            if (strlen(line) == MAX_LINE && !strchr(line, '\n')) {
                int c;
                while ((c = getchar()) != '\n' && c != EOF) {}
                puts("Слишком длинная команда. Максимум 511 байт.");
                continue;
            }

            line[strcspn(line, "\r\n")] = '\0';
            if (!line[0])
                continue;
            if (strcmp(line, "/help") == 0) {
                help();
                continue;
            }
            if (!send_request(server, line))
                return 1;
            if (strcmp(line, "/quit") == 0) {
                quitting = 1;
                input[1].fd = -1;  /* дождаться последних ответов и закрытия FIFO */
            }
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    /* Без буферизации poll видит и команды, поданные из файла или скрипта. */
    setvbuf(stdin, NULL, _IONBF, 0);
    setvbuf(stdout, NULL, _IONBF, 0);
    char login[64];
    if (argc == 1) {
        printf("Логин: ");
        if (!fgets(login, sizeof(login), stdin))
            return 1;
        login[strcspn(login, "\r\n")] = '\0';
    }
    const char *name = argc == 1 ? login : argv[1];
    if (argc > 2 || !valid_name(name)) {
        fprintf(stderr, "Логин: 1–24 латинские буквы, цифры или _\n");
        return 1;
    }

    setup();
    char path[PATH_SIZE];
    pipe_path(path, 0);
    int server = open(path, O_WRONLY | O_NONBLOCK | O_NOFOLLOW);
    if (server == -1) {
        fprintf(stderr, "Сервер недоступен. Сначала запустите ./server\n");
        return 1;
    }

    pipe_path(path, getpid());
    if (mkfifo(path, 0600) == -1) {
        perror("mkfifo");
        return 1;
    }
    int inbox = open(path, O_RDONLY | O_NONBLOCK);
    int status = 1;
    if (inbox == -1)
        perror("open");
    else {
        status = chat(server, inbox, name);
        close(inbox);
    }
    unlink(path);
    close(server);
    return status;
}
