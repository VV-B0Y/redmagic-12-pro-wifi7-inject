CC ?= cc
CFLAGS := -std=c11 -Wall -Wextra -g -O0
INCLUDES := -I. -Itests

.PHONY: all test clean

# Until main.c + libnl wiring arrive (Task 3), `all` just compiles the core.
all: capture.o

capture.o: capture.c sense.h capture.h
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<

# Host unit tests: pure C, no libnl.
test:
	$(CC) $(CFLAGS) $(INCLUDES) -o test.run tests/test_capture.c capture.c
	./test.run
	@rm -f test.run

clean:
	rm -f *.o tests/*.o $(TARGET) rm12-sense test.run
