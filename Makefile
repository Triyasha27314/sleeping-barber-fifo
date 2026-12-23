CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -O2

.PHONY: all test clean
all: barber

barber: sleeping_barber.c
	$(CC) $(CFLAGS) $< -o $@ -pthread

test:
	python3 -m unittest discover -s tests -v

clean:
	rm -f barber
