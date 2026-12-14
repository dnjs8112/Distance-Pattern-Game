CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -O2 -pthread

.PHONY: all clean

all: distance_game start

distance_game: main.c game_ioctl.h
	$(CC) $(CFLAGS) -o $@ main.c

start: launcher.c
	$(CC) $(CFLAGS) -o $@ launcher.c

clean:
	rm -f distance_game start