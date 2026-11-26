CC      ?= cc
CFLAGS  ?= -O2 -g
CFLAGS  += -std=c99 -Wall -Wextra -Wpedantic
PREFIX  ?= /usr/local

SRC = src/main.c src/parse.c src/sop.c src/assemble.c src/output.c
OBJ = $(SRC:.c=.o)

all: galasm

galasm: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LDFLAGS)

$(OBJ): src/galasm.h

test: galasm
	python3 -I tests/run_tests.py ./galasm
	python3 -I tests/check_examples.py ./galasm

install: galasm
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 galasm $(DESTDIR)$(PREFIX)/bin/galasm

clean:
	rm -f galasm $(OBJ)
	rm -rf tests/out

.PHONY: all test install clean
