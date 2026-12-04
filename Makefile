CC      = gcc
CFLAGS  = -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L -g
SRC     = src/main.c src/parse.c src/execute.c
OBJ     = $(SRC:.c=.o)
TARGET  = mini-shell

$(TARGET): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ)

src/%.o: src/%.c src/parse.h src/execute.h
	$(CC) $(CFLAGS) -c $< -o $@

test: $(TARGET)
	./tests/run_tests.sh

clean:
	rm -f $(OBJ) $(TARGET)

.PHONY: test clean
