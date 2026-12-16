/* abi_contract.cpp — the §5.2 contract suite for the C-ABI (§3.2 rules 1–4).
 *
 * Each "Done when" item of tasks.md T5 is demonstrated here against the
 * fixture corpus (argv[1] = fixtures directory). The suite counts PASS/FAIL
 * and exits non-zero on any failure — no silent green.
 *
 * It links against the Rust staticlib: pst_bridge.cpp contributes only
 * compile-time layout pins, the exports themselves are Rust (§3.2 rule 5).
 */
#include <cstdio>
#include <cstring>
#include <string>

#include "pst_abi.h"

static int passes = 0;
static int failures = 0;

static void check(bool condition, const char* what) {
    if (condition) {
        ++passes;
    } else {
        ++failures;
        std::printf("FAIL: %s\n", what);
    }
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: abi_contract <fixtures-dir>\n");
        return 2;
    }
    const std::string fixtures = argv[1];
    const auto fixture = [&](const char* name) { return fixtures + "/" + name; };

    /* Enum sync (§5.2): header constant vs Rust variant count. */
    check(pst_abi_version() == PST_ABI_VERSION, "pst_abi_version() == 1");
    check(pst_abi_variant_count() == PST_ABI_ERROR_VARIANT_COUNT,
          "Rust variant count == PST_ABI_ERROR_VARIANT_COUNT (9)");

    /* Rule 1: malformed arguments return PST_ERR_ARG, never crash. */
    check(pst_open(fixture("clean.pst").c_str(), nullptr) == PST_ERR_ARG,
          "null out -> PST_ERR_ARG, no crash");
    pst_open_result r = {};
    check(pst_open(nullptr, &r) == PST_ERR_ARG, "null path -> PST_ERR_ARG");
    check(r.code == PST_ERR_ARG, "out->code written on null path (rule 1)");
    check(r.folders == nullptr && r.handle == 0, "error result has no array/handle");
    check(pst_open("", &r) == PST_ERR_ARG, "empty path -> PST_ERR_ARG");
    check(r.code == PST_ERR_ARG, "out->code written on empty path");

    /* Missing file maps to the IO variant, still with a written code. */
    pst_open_result r2 = {};
    check(pst_open(fixture("does-not-exist.pst").c_str(), &r2) == PST_ERR_IO_MISSING,
          "missing file -> PST_ERR_IO_MISSING");

    /* Rule 1 + enum mapping: a non-PST file. */
    pst_open_result g = {};
    check(pst_open(fixture("garbage.bin").c_str(), &g) == PST_ERR_NOT_A_PST,
          "garbage.bin -> PST_ERR_NOT_A_PST");
    check(g.folders == nullptr && g.folder_count == 0 && g.handle == 0,
          "error result: folders NULL, count 0, handle 0");
    pst_result_free(&g); /* idempotent even on an error result */

    /* Success path: nested.pst — ordering, counts and validity until free. */
    pst_open_result n = {};
    check(pst_open(fixture("nested.pst").c_str(), &n) == PST_OK, "nested.pst -> PST_OK");
    check(n.handle != 0, "success carries a non-zero handle");
    check(n.folder_count == 4, "nested.pst yields 4 folders (root container excluded)");
    const uint64_t want_ids[4] = {1, 2, 4, 3};
    const uint64_t want_parents[4] = {0, 1, 1, 2};
    const uint32_t want_depths[4] = {1, 2, 2, 3};
    const uint32_t want_counts[4] = {10, 4, 2, 3};
    const char* want_names[4] = {"Postfach", "Inbox", "Sent", "Archive"};
    bool names_valid = true, counts_valid = true;
    for (uint32_t i = 0; i < n.folder_count; ++i) {
        names_valid = names_valid && n.folders[i].name &&
                      std::strcmp(n.folders[i].name, want_names[i]) == 0;
        counts_valid = counts_valid && n.folders[i].id == want_ids[i] &&
                       n.folders[i].parent_id == want_parents[i] &&
                       n.folders[i].depth == want_depths[i] &&
                       n.folders[i].mail_count == want_counts[i] &&
                       n.folders[i].provisional == 1;
    }
    check(names_valid, "array content valid until pst_result_free: names");
    check(counts_valid, "array content valid until pst_result_free: ids/parents/depths/counts");
    check(n.mail_estimate == 19, "mail_estimate re-summed from the emitted tree");
    check((n.flags & 1u) == 0, "nested.pst is not truncated");
    check(n.detail == nullptr, "detail NULL in FEAT-001 (message table is T6's half)");
    check(pst_close(n.handle) == PST_OK, "pst_close(handle) -> PST_OK");

    /* Rule 3: free releases ownership, zeroes the fields, double-free safe. */
    pst_result_free(&n);
    check(n.folders == nullptr && n.folder_count == 0 && n.handle == 0 && n.code == PST_OK,
          "pst_result_free zeroes the result");
    pst_result_free(&n);
    check(true, "double pst_result_free does not crash (idempotent)");

    /* Empty tree: no-folders.pst -> zero folders, NULL array (not dangling). */
    pst_open_result nf = {};
    check(pst_open(fixture("no-folders.pst").c_str(), &nf) == PST_OK, "no-folders.pst -> PST_OK");
    check(nf.folder_count == 0 && nf.folders == nullptr, "empty tree: count 0, folders NULL");
    pst_result_free(&nf);
    check(true, "pst_result_free on an empty tree is safe");

    /* Short-read walk (FEAT-002 D-103): the cause is a short read, not a cap
       hit, so bit 0 stays clear; bit 1 is not mirrored yet (T6). The partial
       tree is still delivered. */
    pst_open_result t = {};
    check(pst_open(fixture("truncated.pst").c_str(), &t) == PST_OK, "truncated.pst -> PST_OK");
    check((t.flags & 1u) == 0, "truncated.pst: a short read is not a cap hit (D-103), bit 0 clear");
    check(t.folder_count == 2, "truncated.pst yields the partial tree (2 folders)");
    pst_result_free(&t);

    /* Rule 4: pst_close(0) is a no-op. */
    check(pst_close(0) == PST_OK, "pst_close(0) is a no-op returning PST_OK");

#ifdef PST_ABI_TEST_PROBE
    /* Rule 2: a Rust panic surfaces as PST_ERR_INTERNAL, never unwinds. */
    check(pst_probe_panic() == PST_ERR_INTERNAL, "deliberate panic -> PST_ERR_INTERNAL");
#endif

    std::printf("ABI contract: %d passed, %d failed\n", passes, failures);
    return failures == 0 ? 0 : 1;
}
