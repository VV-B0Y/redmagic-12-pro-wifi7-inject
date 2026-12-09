#ifndef RUNNER_H
#define RUNNER_H

#include <stdio.h>

static int runner_failures = 0; /* cumulative across all tests (exit code) */
static int runner_current = 0;  /* failures in the current test */

#define ASSERT(cond)                                                          \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "ASSERTION FAILED at %s:%d: %s\n", __FILE__,      \
                    __LINE__, #cond);                                         \
            runner_current = 1;                                               \
            runner_failures = 1;                                              \
        }                                                                     \
    } while (0)

#define TEST(name) static void name(void)

#define RUN_TEST(name)                                                        \
    do {                                                                      \
        runner_current = 0;                                                   \
        fprintf(stderr, "  %s ... ", #name);                                  \
        name();                                                               \
        fprintf(stderr, runner_current ? "FAIL\n" : "ok\n");                  \
    } while (0)

#endif /* RUNNER_H */
