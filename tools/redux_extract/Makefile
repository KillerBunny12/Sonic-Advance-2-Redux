# Sonic Advance 2 Redux - asset extractor (command line version; the launcher links redux_extract.c directly)
CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra

redux_extract$(EXE): redux_extract.c redux_extract.h
	$(CC) $(CFLAGS) -DRX_MAIN redux_extract.c -o $@

clean:
	rm -f redux_extract redux_extract.exe
