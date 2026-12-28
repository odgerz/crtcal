CC = gcc
CFLAGS = -std=c11 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wformat=2 -Wconversion -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE
LDLIBS = -lSDL2 -lGL -lm -lz

SRCS = src/pattern.c src/hud.c src/main.c
OBJS = $(SRCS:.c=.o)
TARGET = crtcal

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) $(LDLIBS)

src/%.o: src/%.c src/crtcal.h
	$(CC) $(CFLAGS) -c $< -o $@

test: $(TARGET)
	./$(TARGET) --self-test

clean:
	rm -f $(OBJS) $(TARGET)
