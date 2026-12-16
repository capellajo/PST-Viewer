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
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>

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
    check(pst_abi_version() == PST_ABI_VERSION, "pst_abi_version() == PST_ABI_VERSION (3)");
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
    bool nested_undamaged = true;
    for (uint32_t i = 0; i < n.folder_count; ++i) {
        nested_undamaged = nested_undamaged && n.folders[i].damaged == 0;
    }
    check(nested_undamaged, "nested.pst: every folder is undamaged (damaged byte 0)");
    check((n.flags & 2u) == 0, "nested.pst is not damaged");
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
       hit, so bit 0 stays clear and bit 1 is set. The partial tree is still
       delivered, and every emitted folder carries the damage byte. */
    pst_open_result t = {};
    check(pst_open(fixture("truncated.pst").c_str(), &t) == PST_OK, "truncated.pst -> PST_OK");
    check((t.flags & 1u) == 0, "truncated.pst: a short read is not a cap hit (D-103), bit 0 clear");
    check((t.flags & 2u) != 0, "truncated.pst: the short read is damage, bit 1 set");
    check(t.folder_count == 2, "truncated.pst yields the partial tree (2 folders)");
    bool partial_all_damaged = true;
    for (uint32_t i = 0; i < t.folder_count; ++i) {
        partial_all_damaged = partial_all_damaged && t.folders[i].damaged == 1;
    }
    check(partial_all_damaged, "truncated.pst: both emitted folders are flagged damaged");
    pst_result_free(&t);

    /* Unresolvable child reference (D-105): damaged.pst clips exactly one
       NPTR, so bit 1 is set, bit 0 stays clear, and the damage lands on the
       parent of the clipped reference — not on the whole tree. */
    pst_open_result d = {};
    check(pst_open(fixture("damaged.pst").c_str(), &d) == PST_OK, "damaged.pst -> PST_OK");
    check((d.flags & 1u) == 0, "damaged.pst: no cap was hit, bit 0 clear");
    check((d.flags & 2u) != 0, "damaged.pst: a reference failed to resolve, bit 1 set");
    check(d.folder_count == 3, "damaged.pst yields 3 folders");
    const uint64_t damaged_ids[3] = {1, 2, 3};
    bool damage_matches = true;
    for (uint32_t i = 0; i < d.folder_count; ++i) {
        const uint8_t expected = d.folders[i].id == 1 ? 1 : 0;
        damage_matches = damage_matches && d.folders[i].id == damaged_ids[i] &&
                        d.folders[i].damaged == expected;
    }
    check(damage_matches, "damaged.pst: only folder 1 (the clipped reference's parent) is damaged");
    pst_result_free(&d);

    /* Encrypted corpus member (FEAT-002 T3/D-101) at the boundary: the code
       arrives, no array is handed out, and freeing an error result is safe. */
    pst_open_result e = {};
    check(pst_open(fixture("encrypted.pst").c_str(), &e) == PST_ERR_ENCRYPTED,
          "encrypted.pst -> PST_ERR_ENCRYPTED");
    check(e.folders == nullptr && e.folder_count == 0 && e.handle == 0,
          "encrypted.pst: error result carries no array and no handle");
    pst_result_free(&e);
    check(true, "pst_result_free on an encrypted error does not crash");

    /* Rule 4: pst_close(0) is a no-op. */
    check(pst_close(0) == PST_OK, "pst_close(0) is a no-op returning PST_OK");

    /* ---- FEAT-003 §3.1/§3.3: the v3 index exports (T5) ---- */

    /* §3.1 no-index path: without PST_INDEX_DB the worker never starts, and
       progress reports a finished, empty index. */
    unsetenv("PST_INDEX_DB");
    pst_open_result ni = {};
    check(pst_open(fixture("nested.pst").c_str(), &ni) == PST_OK,
          "nested.pst opens without PST_INDEX_DB");
    pst_progress np = {};
    check(pst_index_progress(ni.handle, &np) == PST_OK, "pst_index_progress without a worker -> PST_OK");
    check(np.done == 1 && np.mails_indexed == 0 && np.aborted == 0 && np.failed == 0,
          "no worker: progress reports done=1, mails_indexed=0 (§3.1)");
    pst_folder nbuf[8] = {};
    check(pst_folder_snapshot(ni.handle, nbuf, 8) == 0,
          "pst_folder_snapshot without a store returns 0 rows (deviation, tasks T5)");
    pst_mail mbox[4] = {};
    uint32_t mcnt = 42;
    check(pst_mail_list(ni.handle, 1, 0, 4, mbox, &mcnt) == PST_OK,
          "pst_mail_list without a store -> PST_OK");
    check(mcnt == 0, "pst_mail_list without a store writes out_count 0");
    pst_close(ni.handle);

    /* Rule 1 for the v3 exports: NULL out / unknown handle -> PST_ERR_ARG,
       and the out buffer is zeroed before the error is returned. */
    pst_progress zp = {9, 9, 9, 9, 9};
    check(pst_index_progress(ni.handle, &zp) == PST_ERR_ARG,
          "pst_index_progress on a closed handle -> PST_ERR_ARG (unknown handle)");
    check(zp.mails_indexed == 0 && zp.done == 0, "pst_index_progress zeroes out before an error (rule 1)");
    check(pst_index_progress(0, nullptr) == PST_ERR_ARG, "pst_index_progress(NULL out) -> PST_ERR_ARG");
    check(pst_index_cancel(0) == PST_ERR_ARG, "pst_index_cancel(0) -> PST_ERR_ARG");
    pst_folder sbuf[4] = {};
    check(pst_folder_snapshot(0, sbuf, 4) == PST_ERR_ARG, "pst_folder_snapshot(0, ...) -> PST_ERR_ARG");
    check(pst_folder_snapshot(1, nullptr, 4) == PST_ERR_ARG, "pst_folder_snapshot(NULL out) -> PST_ERR_ARG");
    uint32_t zc = 7;
    pst_mail mb[1] = {};
    check(pst_mail_list(0, 1, 0, 1, mb, &zc) == PST_ERR_ARG, "pst_mail_list(0, ...) -> PST_ERR_ARG");
    check(zc == 0, "pst_mail_list zeroes out_count before an error");
    pst_mail_free(nullptr, 0);
    check(true, "pst_mail_free(NULL, 0) does not crash");

    /* §3.1: PST_INDEX_DB starts the worker inside pst_open. mails.pst carries
       a real 250-record item table (D-116), so the worker reaches a terminal
       state in milliseconds — the poll loop just makes the timing explicit. */
    const std::string db = "/tmp/pst_abi_contract_index.db";
    std::remove(db.c_str());
    setenv("PST_INDEX_DB", db.c_str(), 1);
    pst_open_result m = {};
    check(pst_open(fixture("mails.pst").c_str(), &m) == PST_OK, "mails.pst -> PST_OK with PST_INDEX_DB");
    check(m.mail_estimate == 250, "mails.pst mail_estimate is 250");

    pst_progress p = {};
    bool monotone = true;
    uint32_t previous = 0;
    int polls = 0;
    for (;;) {
        if (pst_index_progress(m.handle, &p) != PST_OK) break;
        monotone = monotone && p.mails_indexed >= previous;
        previous = p.mails_indexed;
        ++polls;
        if (p.done || p.aborted || p.failed || polls >= 1000) break;
        usleep(10000); /* 10 ms */
    }
    check(polls < 1000, "the worker reaches a terminal state within 10 s");
    check(monotone, "AC-02: mails_indexed never decreases between polls");
    check(p.done == 1 && p.aborted == 0 && p.failed == 0,
          "worker ran to completion: done=1, aborted=0, failed=0 (ui-design §5)");
    check(p.mails_indexed == 250, "all 250 records committed in 100-record chunks (D-109)");
    check(p.mail_estimate == 250, "progress carries the re-summed estimate");

    /* §3.3: pst_index_cancel on a finished worker is a no-op returning PST_OK. */
    check(pst_index_cancel(m.handle) == PST_OK, "pst_index_cancel on a finished worker -> PST_OK no-op");
    pst_progress p2 = {};
    check(pst_index_progress(m.handle, &p2) == PST_OK && p2.done == 1 && p2.aborted == 0,
          "cancel after completion does not flip aborted (§3.3)");

    /* Snapshot after completion: verified counts, provisional cleared
       (FR-BROW-004); the root container is not part of the live tree (§3.3). */
    pst_folder snap[8] = {};
    int rc = pst_folder_snapshot(m.handle, snap, 8);
    check(rc == 4, "pst_folder_snapshot returns the row count (4) on success");
    bool snap_ok = true;
    for (int i = 0; i < rc; ++i) {
        const char* want = snap[i].id == 1 ? "Postfach"
                       : snap[i].id == 2 ? "Inbox"
                       : snap[i].id == 3 ? "Archive" : "Sent";
        uint32_t expected_count = snap[i].id == 1 || snap[i].id == 2 ? 100
                                : snap[i].id == 3 ? 50 : 0;
        snap_ok = snap_ok && snap[i].id >= 1 && snap[i].id <= 4 &&
                  snap[i].name && std::strcmp(snap[i].name, want) == 0 &&
                  snap[i].mail_count == expected_count && snap[i].provisional == 0;
    }
    check(snap_ok, "snapshot: counts 100/100/50/0 verified, provisional cleared (FR-BROW-004)");
    pst_folder cap[2] = {};
    int rc2 = pst_folder_snapshot(m.handle, cap, 2);
    check(rc2 == 2, "pst_folder_snapshot writes only min(rows, max)");
    check(cap[0].name == snap[0].name,
          "snapshot names are cached pointers, not per-poll allocations (D-114)");
    check(pst_folder_snapshot(m.handle, snap, 0) == 0, "max 0 writes nothing and returns 0");

    /* Mail list: the 100-row cap, pagination and the leaked strings. */
    pst_mail page[100] = {};
    uint32_t cnt = 0;
    check(pst_mail_list(m.handle, 1, 0, 500, page, &cnt) == PST_OK, "pst_mail_list folder 1 -> PST_OK");
    check(cnt == 100, "limit 500 capped to 100 (D-109); cap enforced in Rust per rule 5 (deviation, T5)");
    bool rows_ok = true;
    for (uint32_t i = 0; i < cnt; ++i) {
        const std::string want_subject = "Mail " + std::to_string(i);
        const std::string want_sender = "sender" + std::to_string(i);
        rows_ok = rows_ok && page[i].id == static_cast<uint64_t>(i) + 1 &&
                  page[i].folder_id == 1 &&
                  page[i].subject && std::strcmp(page[i].subject, want_subject.c_str()) == 0 &&
                  page[i].sender && std::strcmp(page[i].sender, want_sender.c_str()) == 0 &&
                  page[i].sent_at != nullptr &&
                  page[i].is_read == static_cast<uint8_t>(i % 2) &&
                  page[i].attachment_count == i % 3 &&
                  page[i].body_length == 24;
    }
    check(rows_ok, "mail rows: ids 1..100 in rowid order, fixtures' subjects/senders/flags intact");

    pst_mail page2[100] = {};
    uint32_t cnt2 = 0;
    check(pst_mail_list(m.handle, 1, 100, 100, page2, &cnt2) == PST_OK && cnt2 == 0,
          "offset past the end of a 100-mail folder yields 0 rows");
    pst_mail page3[100] = {};
    uint32_t cnt3 = 0;
    check(pst_mail_list(m.handle, 2, 0, 100, page3, &cnt3) == PST_OK && cnt3 == 100 &&
          std::strcmp(page3[0].subject, "Mail 100") == 0,
          "folder 2: 100 rows, first is Mail 100 (slice boundary)");
    check(pst_mail_list(m.handle, 3, 0, 100, page3, &cnt3) == PST_OK && cnt3 == 50 &&
          std::strcmp(page3[0].subject, "Mail 200") == 0,
          "folder 3: 50 rows, first is Mail 200 (last partial chunk, D-113)");
    check(pst_mail_list(m.handle, 4, 0, 100, page3, &cnt3) == PST_OK && cnt3 == 0,
          "folder 4 (empty slice): 0 rows");

    pst_mail_free(page, cnt);
    bool freed_ok = true;
    for (uint32_t i = 0; i < cnt; ++i) {
        freed_ok = freed_ok && page[i].subject == nullptr && page[i].sender == nullptr &&
                   page[i].sent_at == nullptr;
    }
    check(freed_ok, "pst_mail_free releases the heap strings and zeroes the pointers (§3.3)");
    pst_mail_free(page, cnt);
    check(true, "double pst_mail_free does not crash (zeroed pointers are skipped)");

    check(pst_close(m.handle) == PST_OK, "pst_close on an indexed handle -> PST_OK");
    std::remove(db.c_str());

#ifdef PST_ABI_TEST_PROBE
    /* Rule 2: a Rust panic surfaces as PST_ERR_INTERNAL, never unwinds. */
    check(pst_probe_panic() == PST_ERR_INTERNAL, "deliberate panic -> PST_ERR_INTERNAL");
#endif

    std::printf("ABI contract: %d passed, %d failed\n", passes, failures);
    return failures == 0 ? 0 : 1;
}
