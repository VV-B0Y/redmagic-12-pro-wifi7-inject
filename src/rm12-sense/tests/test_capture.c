#include "capture.h"
#include "runner.h"
#include <stdio.h>
#include <string.h>

static void test_capture_roundtrip(void) {
    int8_t bins[4] = {-10, -20, -30, -40};
    spectral_report r = {
        .ts_ns = 123,
        .freq_khz = 5180000,
        .bw_mhz = 80,
        .noise_dbm = -96,
        .nbins = 4,
        .bins = bins
    };
    cap_t *c = cap_open("/tmp/t.bin", 0);
    ASSERT(c);
    ASSERT(cap_write_spectral(c, &r) == 0);
    cap_close(c);

    spectral_report g;
    int8_t gb[4];
    ASSERT(cap_read_spectral("/tmp/t.bin", &g, gb, 4) == 0);
    ASSERT(g.freq_khz == 5180000 && g.nbins == 4 && gb[0] == -10 && gb[3] == -40);

    /* clean up */
    remove("/tmp/t.bin");
}

static void test_capture_json(void) {
    int8_t bins[2] = {-50, -70};
    spectral_report r = {
        .ts_ns = 1000,
        .freq_khz = 5745000,
        .bw_mhz = 40,
        .noise_dbm = -85,
        .nbins = 2,
        .bins = bins
    };
    FILE *f = fopen("/tmp/t.json", "w");
    ASSERT(f);
    cap_emit_json_spectral(f, &r);
    fputc('\n', f);
    fclose(f);

    FILE *in = fopen("/tmp/t.json", "r");
    ASSERT(in);
    char line[1024];
    ASSERT(fgets(line, sizeof(line), in) != NULL);
    fclose(in);
    ASSERT(strstr(line, "\"freq_khz\":5745000") != NULL);
    ASSERT(strstr(line, "\"nbins\":2") != NULL);
    ASSERT(strstr(line, "\"bins\":[-50,-70]") != NULL);
    remove("/tmp/t.json");
}

int main(void) {
    RUN_TEST(test_capture_roundtrip);
    RUN_TEST(test_capture_json);
    return runner_failures ? 1 : 0;
}
