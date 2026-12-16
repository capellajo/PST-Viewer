/* pst_abi.h — the C-ABI surface of pstcore (technical-design §3.2, §3.3).
 *
 * The enum, the structs and the exports are §3.2/§3.3 verbatim. Two
 * additions serve the §5.2 enum-sync check (boundary rule 5 keeps all
 * deciding logic in Rust, so the header only pins the contract):
 *   - PST_ABI_ERROR_VARIANT_COUNT, matched at test time against
 *     pst_abi_variant_count() (the Rust side keeps this constant in sync by
 *     walking every PstError variant through map_error in tests/abi_layout.rs;
 *     std::mem::variant_count is unstable on this toolchain);
 *   - pst_probe_panic, the deliberately panicking path behind
 *     PST_ABI_TEST_PROBE, proving rule 2 (panic -> PST_ERR_INTERNAL).
 */
#ifndef PST_ABI_H
#define PST_ABI_H

#include <stdint.h>

/* FEAT-003 §3.3 bumps the version: pst_progress, pst_mail and the five
 * index exports join the surface (D-107..D-110). */
#define PST_ABI_VERSION 3
#define PST_ABI_ERROR_VARIANT_COUNT 9

typedef enum {
    PST_OK              = 0,
    PST_ERR_NOT_A_PST   = 1,
    PST_ERR_IO_MISSING  = 2,
    PST_ERR_IO_PERM     = 3,
    PST_ERR_IO_LOCKED   = 4,
    PST_ERR_UNSUPPORTED = 5,
    PST_ERR_ENCRYPTED   = 6,
    PST_ERR_BAD_STRUCT  = 7,
    PST_ERR_ARG         = 8,
    PST_ERR_INTERNAL    = 9
} pst_error_code;

typedef struct {
    uint64_t id;
    uint64_t parent_id;      /* 0 = no parent (root container) */
    uint32_t depth;
    const char* name;        /* UTF-8, owned by the result */
    uint32_t mail_count;
    uint8_t  provisional;    /* 1 = count may still grow (FEAT-003) */
    uint8_t  damaged;        /* 1 = a child reference of this folder failed to
                             * resolve, so its subtree is provably incomplete
                             * (FEAT-002, D-105) */
} pst_folder;

typedef struct {
    pst_error_code  code;
    uint64_t        handle;        /* 0 unless code == PST_OK */
    const pst_folder* folders;     /* contiguous array; NULL on error */
    uint32_t        folder_count;
    uint32_t        mail_estimate;
    uint8_t         flags;         /* bit 0: walk stopped at a cap (truncated);
                                    * bit 1: a reference failed to resolve
                                    * somewhere in the walk (damaged) */
    const char*     detail;        /* UTF-8 diagnostic or NULL */
} pst_open_result;

/* FEAT-003 §3.3: worker progress. Field list exactly as §3.3 writes it;
 * the measured LP64 size is 12 bytes — amendment D-118 pins the measured
 * value (the §3.3 prose said 16, which LP64 alignment contradicts). */
typedef struct {
    uint32_t mails_indexed;
    uint32_t mail_estimate;
    uint8_t  done;
    uint8_t  aborted;
    uint8_t  failed;
} pst_progress;

/* FEAT-003 §3.3: one indexed mail. subject/sender/sent_at are heap strings
 * owned by the caller and released by pst_mail_free; sender/sent_at are NULL
 * when absent. Measured 64 bytes on LP64 (§3.3 prose said 56 — D-118). */
typedef struct {
    uint64_t    id;
    uint64_t    folder_id;
    const char* subject;
    const char* sender;
    const char* sent_at;
    uint8_t     is_read;
    uint32_t    attachment_count;
    uint64_t    body_offset;
    uint64_t    body_length;
} pst_mail;

/* The exports are Rust #[no_mangle] extern "C" functions: when this header
 * is consumed by C++ (the bridge, the Qt shell), the declarations must carry
 * C linkage or the linker looks for mangled names that do not exist. */
#ifdef __cplusplus
extern "C" {
#endif

pst_error_code pst_open(const char* path, pst_open_result* out);
pst_error_code pst_close(uint64_t handle);
void         pst_result_free(pst_open_result* out);
uint32_t     pst_abi_version(void);
uint32_t     pst_abi_variant_count(void);

/* FEAT-003 §3.3 index exports, signatures verbatim. pst_folder_snapshot
 * returns the number of rows written (>= 0) on success, an error code
 * otherwise; pst_mail_list returns PST_OK and writes *out_count. */
int pst_index_progress(uint64_t handle, pst_progress* out);
int pst_index_cancel(uint64_t handle);
int pst_folder_snapshot(uint64_t handle, pst_folder* out, uint32_t max);
int pst_mail_list(uint64_t handle, uint64_t folder_id, uint32_t offset,
                  uint32_t limit, pst_mail* out, uint32_t* out_count);
void pst_mail_free(pst_mail* mails, uint32_t count);

#ifdef PST_ABI_TEST_PROBE
/* Contract-test only: surfaces a panic as PST_ERR_INTERNAL (rule 2). */
int32_t pst_probe_panic(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* PST_ABI_H */
