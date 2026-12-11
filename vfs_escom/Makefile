CC      = gcc
CFLAGS  = -std=c11 -Wall -Wextra -Werror -O2 -Iinclude
TARGET  = vfs
SRCS    = src/main.c src/vfs_format.c src/vfs_io.c src/vfs_ops.c
OBJS    = $(SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $(TARGET) $(OBJS)

src/%.o: src/%.c include/vfs_types.h include/vfs_ops.h
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: all clean
