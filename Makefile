all: toyforth

toyforth: toyforth.c
		$(CC) toyforth.c -Wall -W -O2 -o toyforth

clean:
	rm -rf toyforth
