CC = gcc
CFLAGS = -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Wpedantic -O2

.PHONY: all clean test

all: server client

server: server.c common.c chat.h
	$(CC) $(CFLAGS) server.c common.c -o server

client: client.c common.c chat.h
	$(CC) $(CFLAGS) client.c common.c -o client

test: all
	sh test.sh

clean:
	rm -f server client
