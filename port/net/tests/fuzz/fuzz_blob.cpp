/* docs/REVIEW-NET-1224.md: board data with records from another console.  See fuzz_blob_eng.c. */
#include "fuzz_common.h"
extern "C" { int blob_size(void); void blob_seed(int n, uint8_t* out); int blob_run(const uint8_t* d, int n); }
static uint64_t s_yes, s_no;
static void one(const uint8_t* d, size_t n) { (blob_run(d, (int)n) ? s_yes : s_no)++; }
int main(int argc, char** argv) {
    std::vector<Bytes> seeds;
    for (int i = 0; i < 12; i++) { Bytes b((size_t)blob_size()); blob_seed(i, b.data()); seeds.push_back(b); }
    const int rc = fuzz_main(argc, argv, "blob", one, seeds);
    printf("blob: %llu taken, %llu refused\n", (unsigned long long)s_yes, (unsigned long long)s_no); return rc;
}
