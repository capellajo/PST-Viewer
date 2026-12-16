/* pst_bridge.cpp — the assert-only mirror TU of the C-ABI (§3.2, rule 5).
 *
 * §3.2 rule 5: "The bridge contains no logic: it marshals, it does not
 * decide." Every exported call's body therefore lives in the Rust crate
 * (src/abi.rs), including the `catch_unwind` guard rule 2 requires —
 * `catch_unwind` is a Rust construct, so the unwinding shield sits on the
 * Rust export itself and the C++ side stays compile-time-only.
 *
 * This TU's job is to pin the two languages to one contract at build time:
 * the enum values, both struct layouts (LP64 — both CI targets, Ubuntu LTS
 * and Windows 10+, are LP64) and the variant count must agree with the
 * header, or the bridge does not build at all.
 */
#include <cstddef>

#include "pst_abi.h"

/* Enum values identical to src/abi.rs's constants. */
static_assert(PST_OK == 0, "PST_OK");
static_assert(PST_ERR_NOT_A_PST == 1, "PST_ERR_NOT_A_PST");
static_assert(PST_ERR_IO_MISSING == 2, "PST_ERR_IO_MISSING");
static_assert(PST_ERR_IO_PERM == 3, "PST_ERR_IO_PERM");
static_assert(PST_ERR_IO_LOCKED == 4, "PST_ERR_IO_LOCKED");
static_assert(PST_ERR_UNSUPPORTED == 5, "PST_ERR_UNSUPPORTED");
static_assert(PST_ERR_ENCRYPTED == 6, "PST_ERR_ENCRYPTED");
static_assert(PST_ERR_BAD_STRUCT == 7, "PST_ERR_BAD_STRUCT");
static_assert(PST_ERR_ARG == 8, "PST_ERR_ARG");
static_assert(PST_ERR_INTERNAL == 9, "PST_ERR_INTERNAL");
// PST_OK is not an error variant, so the nine PST_ERR_* codes run 1..9:
// the highest code equals the error-variant count.
static_assert(PST_ERR_INTERNAL == PST_ABI_ERROR_VARIANT_COUNT,
              "highest enum code must equal the error-variant count");
static_assert(PST_ABI_VERSION == 3, "ABI version pinned to 3 (FEAT-003 §3.3, D-107..D-110)");

/* pst_folder layout: id@0, parent_id@8, depth@16, name@24, mail_count@32,
 * provisional@36, damaged@37, total 40 bytes (the new byte slots into the
 * existing trailing padding — the struct does not grow). */
static_assert(sizeof(pst_folder) == 40, "pst_folder size (LP64)");
static_assert(offsetof(pst_folder, parent_id) == 8, "pst_folder.parent_id");
static_assert(offsetof(pst_folder, depth) == 16, "pst_folder.depth");
static_assert(offsetof(pst_folder, name) == 24, "pst_folder.name");
static_assert(offsetof(pst_folder, mail_count) == 32, "pst_folder.mail_count");
static_assert(offsetof(pst_folder, provisional) == 36, "pst_folder.provisional");
static_assert(offsetof(pst_folder, damaged) == 37, "pst_folder.damaged");

/* pst_open_result layout: code@0, handle@8, folders@16, folder_count@24,
 * mail_estimate@28, flags@32, detail@40, total 48 bytes. */
static_assert(sizeof(pst_open_result) == 48, "pst_open_result size (LP64)");
static_assert(offsetof(pst_open_result, handle) == 8, "pst_open_result.handle");
static_assert(offsetof(pst_open_result, folders) == 16, "pst_open_result.folders");
static_assert(offsetof(pst_open_result, folder_count) == 24, "pst_open_result.folder_count");
static_assert(offsetof(pst_open_result, mail_estimate) == 28, "pst_open_result.mail_estimate");
static_assert(offsetof(pst_open_result, flags) == 32, "pst_open_result.flags");
static_assert(offsetof(pst_open_result, detail) == 40, "pst_open_result.detail");

/* pst_progress layout (FEAT-003 §3.3): mails_indexed@0, mail_estimate@4,
 * done@8, aborted@9, failed@10, total 12 bytes. D-118: §3.3's prose said 16
 * bytes, but LP64 alignment of the pinned field list measures 12 — the
 * measured layout is the contract, the field list is unchanged. */
static_assert(sizeof(pst_progress) == 12, "pst_progress size (LP64)");
static_assert(offsetof(pst_progress, mail_estimate) == 4, "pst_progress.mail_estimate");
static_assert(offsetof(pst_progress, done) == 8, "pst_progress.done");
static_assert(offsetof(pst_progress, aborted) == 9, "pst_progress.aborted");
static_assert(offsetof(pst_progress, failed) == 10, "pst_progress.failed");

/* pst_mail layout (FEAT-003 §3.3): id@0, folder_id@8, subject@16, sender@24,
 * sent_at@32, is_read@40, attachment_count@44, body_offset@48,
 * body_length@56, total 64 bytes. D-118: §3.3 said 56 bytes with
 * body_length@48; measurement puts body_offset@48 and body_length@56. */
static_assert(sizeof(pst_mail) == 64, "pst_mail size (LP64)");
static_assert(offsetof(pst_mail, folder_id) == 8, "pst_mail.folder_id");
static_assert(offsetof(pst_mail, subject) == 16, "pst_mail.subject");
static_assert(offsetof(pst_mail, sender) == 24, "pst_mail.sender");
static_assert(offsetof(pst_mail, sent_at) == 32, "pst_mail.sent_at");
static_assert(offsetof(pst_mail, is_read) == 40, "pst_mail.is_read");
static_assert(offsetof(pst_mail, attachment_count) == 44, "pst_mail.attachment_count");
static_assert(offsetof(pst_mail, body_offset) == 48, "pst_mail.body_offset");
static_assert(offsetof(pst_mail, body_length) == 56, "pst_mail.body_length");
