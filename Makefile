# POSIX Shell — Build with strict warnings
CC = gcc
CFLAGS = -Wall -Wextra -Werror -std=c11 -pedantic
TARGET = shell

SRCS = main.c
OBJS = $(SRCS:.c=.o)

# Add more as we create parse.c, execute.c, etc.
# SRCS = main.c parse.c execute.c jobs.c signals.c history.c builtin.c

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: all clean
