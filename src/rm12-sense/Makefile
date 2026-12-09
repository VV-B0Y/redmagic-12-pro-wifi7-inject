CC ?= cc
CFLAGS := -std=c11 -Wall -Wextra -g -O0
INCLUDES := -I. -Itests

.PHONY: all test clean

# Until main.c + libnl wiring arrive (Task 3), `all` just compiles the core.
all: capture.o

capture.o: capture.c sense.h capture.h
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<

# Host unit tests: pure C, no libnl.
test: test_capture test_motion

test_capture:
	$(CC) $(CFLAGS) $(INCLUDES) -o test_capture.run tests/test_capture.c capture.c -lm
	./test_capture.run
	@rm -f test_capture.run

test_motion:
	$(CC) $(CFLAGS) $(INCLUDES) -o test_motion.run tests/test_motion.c motion.c capture.c -lm
	./test_motion.run
	@rm -f test_motion.run

clean:
	rm -f *.o tests/*.o $(TARGET) rm12-sense test.run
