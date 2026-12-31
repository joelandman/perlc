#ifndef PERLC_RUNTIME_H
#define PERLC_RUNTIME_H

#ifdef __cplusplus
extern "C" {
#endif

/* Perl scalar: tagged union holding undef / integer / float / string */
typedef enum {
    PERL_UNDEF      = 0,
    PERL_INT        = 1,
    PERL_FLOAT      = 2,
    PERL_STRING     = 3,
    PERL_REF_SCALAR = 4,
    PERL_REF_ARRAY  = 5,
    PERL_REF_HASH   = 6,
    PERL_FILEHANDLE = 7,
    PERL_CODE_REF   = 8,
    PERL_DIRHANDLE  = 9,
    PERL_FLAT_ARRAY   = 10, /* flat double[] — pval=double*, matchpos=len */
    PERL_THREAD       = 11, /* thread object  — pval=PerlThread* */
    PERL_LIST_RESULT  = 12, /* list-context sub return — pval=PerlArray*; spread by perl_unwrap_list_return */
    PERL_FLOAT_PAIR   = 13, /* 2-elem float array inline: fval=elem[0], matchpos bits=elem[1]; no inner PerlArray */
    PERL_DBI_DBH      = 14, /* DBI database handle — pval=PerlDBIHandle* */
    PERL_DBI_STH      = 15, /* DBI statement handle — pval=PerlDBIStatement* */
    PERL_XS_PTR       = 16, /* opaque native pointer — pval=void* */
    PERL_BIGINT       = 17, /* Math::BigInt — pval=mpz_t* (GMP or mini-gmp), blessed_class="Math::BigInt" */
    PERL_QR           = 18, /* compiled regex — pval=PerlQrRegex* */
    PERL_CPLX_ROW     = 19, /* packed complexes: pval=PerlCplxRow* (interleaved re,im) */
    PERL_PAIR_ELEM    = 20, /* alias of one pair in a CPLX_ROW: pval=PerlCplxRow*, matchpos=idx */
} PerlTag;

/* Stage 35: a row of N complex pairs as contiguous doubles, observed as
   an ARRAY of N 2-element arrayrefs (`$row->[$i]` → (re,im)). Shared by
   PV aliases (refcount); writes through any alias hit the same buffer. */
typedef struct PerlCplxRow {
    double    *data;     /* interleaved re,im — length 2*n */
    long long  n;        /* number of complexes (Perl array length) */
    long long  cap;      /* capacity in pairs */
    int        refcount;
} PerlCplxRow;

/* PV_FLAG_SHARED: cell is a threads::shared variable (see SharedMutex below). */
#define PV_FLAG_SHARED 1u

/* D62: closure-capture reference counting, packed into spare `flags` bits
   (no PerlValue struct growth — see the size/alignment note on `flags`
   below). A PV captured by a closure/sort-comparator is no longer cloned;
   instead its capture count is bumped, and perl_free() defers the real
   free until every capturing closure AND the declaring scope have both
   released their share. PV_FLAG_CAPTURE_RELEASED records that the
   declaring scope's own perl_free() call already happened while captures
   were still outstanding, so the capture-side release that brings the
   count to 0 knows it's safe to actually free. See perl_array_push_capture/
   perl_free/perl_release_capture/perl_closure_release in runtime.c. */
#define PV_FLAG_CAPTURE_RELEASED  2u
#define PV_CAPTURE_SHIFT          2
#define PV_CAPTURE_BITS           20
#define PV_CAPTURE_MASK   (((1u << PV_CAPTURE_BITS) - 1) << PV_CAPTURE_SHIFT)
#define PV_CAPTURE_MAX     ((1u << PV_CAPTURE_BITS) - 1)   /* pin-forever sentinel on overflow */
/* D90: string holds Unicode characters (UTF-8 encoded). length()/substr
   count code points when set; otherwise they count raw bytes (binary /
   pack output, byte strings). Bits 0-21 used by shared/capture above. */
#define PV_FLAG_UTF8              (1u << 22)
/* Hash::Util's lock_value/lock_hash: this scalar is a hash VALUE marked
   read-only — write attempts die "Modification of a read-only value
   attempted". perl_clone drops flags for non-string tags (and only
   copies PV_FLAG_UTF8 for strings), so `my $x = $h{locked}; $x = 5;`
   is unaffected — matches real Perl (the copy is a plain scalar). */
#define PV_FLAG_READONLY          (1u << 23)
/* Immortal interned PVs (perl_alloc_bool's 1 / ""). Never pooled; writes croak. */
#define PV_FLAG_IMMORTAL          (1u << 24)
/* D154: a FLAT_ARRAY / FLOAT_PAIR built from integer expressions (`[1,2]`):
   promotion to a real array boxes integral elements as IVs again, so the
   compact double storage no longer turns them into NVs (Dumper quoted them). */
#define PV_FLAG_INT_ELEMS         (1u << 27)   /* FLAT_ARRAY: all; FLOAT_PAIR: first */
#define PV_FLAG_INT_ELEM2         (1u << 28)   /* FLOAT_PAIR: second element */
#define PV_FLAG_INT_MASK          (PV_FLAG_INT_ELEMS | PV_FLAG_INT_ELEM2)
/* D207: FLAT_ARRAY element-LAYOUT marker. Packed-layout rows (the packflat
   producer hand-out) hold 2N doubles interleaved re/im and carry PER-HALF
   D154 intness (INT_ELEMS = re half, INT_ELEM2 = im half). Plain Stage-22
   rows (literals/fills) hold N doubles, one per array slot, and mark every
   element from INT_ELEMS alone — per-half reads on those would wrongly
   drop IV-ness at odd indices (Dumper quoted '6'). Bits 25 (AUTOFLUSH) and
   26 were both free at read time; 26 is layout-only, never read by
   capture/shared machinery. */
#define PV_FLAG_PK_LAYOUT         (1u << 26)
/* D299d: on a PERL_STRING only (bit 25 is AUTOFLUSH on a filehandle): the
   string was numified with a "isn't numeric" warning; perl caches the
   number on the SV and does not warn again until it is reassigned
   (perl_assign resets the flags). */
#define PV_FLAG_NUMWARNED         (1u << 25)
/* D299e: on a PERL_UNDEF only: a filehandle that was closed (perl's
   "closed filehandle" warning; a never-opened bareword is "unopened") */
#define PV_FLAG_FH_CLOSED         (1u << 25)
/* D154: set on a promoted element: still a PERL_FLOAT (the 2D compound-
   assign fast paths rely on promoted rows holding NVs and update fval in
   place), but it came from an integer literal — Data::Dumper prints it as
   an IV. Any perl_assign to the slot clears it. (Bit 25 is native_stdlib's
   PV_FLAG_AUTOFLUSH.) */
#define PV_FLAG_IV_HINT           (1u << 29)
/* D238: last /g match on this scalar was zero-width. matchpos is the
   reported pos() (the match end, which may be 0). The next /g starts
   one past that. Without the bit, a zero-width match at EOS stored
   length+1 and the following call treated "past the end" as "start
   over", so `while (/( [^\n\r]* )( \r?\n? )/g)` never finished
   (Pod::Simple::parse_string_document). */
#define PV_FLAG_G_BUMP            (1u << 30)
/* Scalar tie: the cell is tied. _pad_reserved holds the TIESCALAR
   object (an owned clone), the same field a tied FILEHANDLE uses. A
   read refreshes the cell from FETCH; perl_assign writes the cell and
   then calls STORE. perl_clone drops the bit, so copies are untied. */
#define PV_FLAG_TIED              (1u << 31)
/* #11: a dualvar string ($!, Scalar::Util::dualvar): an untied PERL_STRING
   whose _pad_reserved carries PV_DUAL_MARK in its top 16 bits and the
   number (a 32-bit int) in its low bits. Plain strings keep 0 there. */
#define PV_DUAL_MARK  0x7D0A000000000000LL
#define PV_DUAL_MASK  0xFFFF000000000000LL
#define PV_IS_DUAL(v) ((v)->tag == PERL_STRING && !((v)->flags & PV_FLAG_TIED) && \
                       ((v)->_pad_reserved & PV_DUAL_MASK) == PV_DUAL_MARK)
#define PV_DUAL_NUM(v) ((long long)(int)((v)->_pad_reserved & 0xFFFFFFFFLL))

typedef struct PerlValue {
    PerlTag      tag;
    unsigned int flags;       /* PV_FLAG_SHARED etc.; fits existing padding slot */
    union {
        long long ival;
        double    fval;
        char     *sval;   /* heap-allocated; NUL-terminated for legacy/strlen()-
                              based consumers, but may contain embedded NUL
                              bytes before that terminator — `slen` below is
                              the authoritative byte length (see D85). */
        void     *pval;   /* for reference types */
    };
    long long matchpos;      /* current /g match offset; 0 = start of string */
    char     *blessed_class; /* NULL unless bless'd */
    /* D85: PerlValue previously had no explicit length field, so any string
       containing an embedded NUL byte (e.g. pack("N", 1234567), a common
       4-byte network-order pack) was silently truncated wherever the
       runtime derived a string's length via strlen() instead of tracking
       it explicitly — which was nearly everywhere. `slen` is the
       authoritative byte length of `sval` for PERL_STRING-tagged values
       (meaningless for other tags); `sval[slen]` is still always a NUL
       terminator for backward compatibility with any remaining
       strlen()-based consumer, but bytes *before* that position may
       legitimately include 0x00. `_pad_reserved` keeps sizeof(PerlValue)
       a multiple of 16 — the lock-free 16-byte CAS (cmpxchg16b/ldxp+stxp,
       see perl_atomic_* and PerlValueAtomic16) requires every
       slab-allocated PerlValue to stay 16-byte aligned, which only holds
       if the struct's own size is a 16-byte multiple. D257: on a
       PERL_FILEHANDLE this field is the TIEHANDLE object (0 if untied).
       Clones copy it, so a stored copy of the handle still prints
       through PRINT. */
    long long slen;
    long long _pad_reserved;
} PerlValue;

/* PV_FLAG_SHARED: variable is a threads::shared variable.  With the new
   layout (Phase 2 of THREADS_SHARED_ATOMIC_PLAN.md) the cell *is* the
   PerlValue; the SharedMutex is allocated lazily on first lock()/cond_wait()
   and kept in a process-wide side-table keyed by the cell address.  The
   old `PerlSharedVar` wrapper has been removed — see git log for the
   one-shot ABI break that landed with this change. */
#include <pthread.h>
#include <stdatomic.h>

typedef struct SharedMutex {
    pthread_mutex_t mu;
    pthread_cond_t  cond;
} SharedMutex;

/* allocation */
PerlValue *perl_alloc_undef(void);
PerlValue *perl_alloc_int(long long v);
PerlValue *perl_alloc_float(double v);

PerlValue *perl_alloc_string(const char *s);
PerlValue *perl_alloc_string_len(const char *s, long long len); /* D85: NUL-safe — s may contain embedded NUL bytes within the first len */
PerlValue *perl_alloc_bool(long long b); /* W1: "1" (IV) or "" — real Perl comparison-true/false values */
char      *perl_to_string_dup_len(const PerlValue *v, long long *out_len); /* D85: NUL-safe perl_to_string_dup, also reports true byte length */
PerlValue *perl_alloc_flat_array(long long n); /* alloc PV with pval=double[n] */
PerlValue *perl_alloc_float_array(long long n); /* alloc FLAT_ARRAY with n zero doubles */
PerlValue *perl_alloc_float_pair(double re, double im); /* PERL_FLOAT_PAIR: inline 2-float */
PerlValue *perl_alloc_cplx_row(long long n); /* PERL_CPLX_ROW of n zero pairs */
PerlValue *perl_cplx_elem(PerlValue *row, long long idx); /* $row->[$i]: PAIR_ELEM view on CPLX_ROW, FLOAT_PAIR clone otherwise */
PerlValue *perl_pack_flat_row(PerlValue *refpv); /* Stage 42: REF'd interleaved numeric row -> CPLX_ROW (NULL = refuse, untouched) */
PerlValue *perl_alloc_xs_ptr(void *p);
PerlValue *perl_clone(const PerlValue *v);
void       perl_free(PerlValue *v);
PerlValue *perl_make_shared_scalar(void); /* threads::shared — alloc bare PV with PV_FLAG_SHARED, no mutex yet */

/* threads::shared — lock/cond */
void perl_lock_shared(PerlValue *pv);          /* lock scalar shared var + push auto-unlock */
void perl_unlock_shared(PerlValue *pv);        /* explicit unlock */
int  perl_cond_timedwait(PerlValue *pv, long long timeout_ms); /* timed wait */
void perl_cond_broadcast_shared(PerlValue *pv); /* broadcast to all */
void perl_cond_wait(PerlValue *pv);            /* cond_wait on shared var's condvar */
void perl_cond_signal(PerlValue *pv);          /* cond_signal */
void perl_cond_broadcast(PerlValue *pv);       /* cond_broadcast */

/* atomic operations for threads::shared */
PerlValue *perl_atomic_load(PerlValue *pv);
PerlValue *perl_atomic_store(PerlValue *pv, PerlValue *v);
PerlValue *perl_atomic_swap(PerlValue *pv, PerlValue *v);
PerlValue *perl_atomic_inc(PerlValue *pv);
PerlValue *perl_atomic_dec(PerlValue *pv);
PerlValue *perl_atomic_add(PerlValue *pv, PerlValue *delta);
PerlValue *perl_atomic_rmw(PerlValue *pv, PerlValue *rhs, int op);  /* *, /, % */

 /* tie/untie — perl_tie is declared after PerlArray. */
 void perl_untie(PerlValue *var_pv);

 /* coercions */
long long  perl_to_int(const PerlValue *v);
double     perl_to_float(const PerlValue *v);
const char *perl_to_string(const PerlValue *v);   /* stable for PERL_STRING/undef, heap for others */
char       *perl_to_string_dup(const PerlValue *v); /* always heap-allocated (caller must free) */
int        perl_defined(const PerlValue *v);
int        perl_is_true(const PerlValue *v);
int        perl_is_bigint_pv(const PerlValue *v); /* D132: cheap tag check for codegen's F64 fast path */
int        perl_is_blessed_pv(const PerlValue *v); /* generalizes perl_is_bigint_pv to any blessed_class */

/* assignment: dst = src  (manages dst's old string if any) */
void perl_assign(PerlValue *dst, const PerlValue *src);

/* arithmetic */
PerlValue *perl_add(const PerlValue *a, const PerlValue *b);
PerlValue *perl_sub(const PerlValue *a, const PerlValue *b);
PerlValue *perl_mul(const PerlValue *a, const PerlValue *b);
/* D199 tail (2026-11-06): the boxed / and % zero-divisor dies take the
   division's own source location (from the codegen call site) so they die
   catchably with the exact real-perl "$@"/stderr text, instead of the old
   uncatchable fprintf+exit(255) ("Illegal division by zero\n", no location). */
PerlValue *perl_div(const PerlValue *a, const PerlValue *b,
                    const char *dfile, int dline);
PerlValue *perl_mod(const PerlValue *a, const PerlValue *b,
                    const char *dfile, int dline);
/* D84: i64 fast-path modulo with eval-catchable zero-divisor check */
long long perl_mod_i64(long long a, long long b, const char *dfile, int dline);
PerlValue *perl_pow(const PerlValue *a, const PerlValue *b);
PerlValue *perl_negate(const PerlValue *a);
PerlValue *perl_bitand(const PerlValue *a, const PerlValue *b);
PerlValue *perl_bitor(const PerlValue *a, const PerlValue *b);
PerlValue *perl_bitxor(const PerlValue *a, const PerlValue *b);
PerlValue *perl_bitnot(const PerlValue *a);
PerlValue *perl_lshift(const PerlValue *a, const PerlValue *b);
PerlValue *perl_rshift(const PerlValue *a, const PerlValue *b);

/* string ops */
PerlValue *perl_concat(const PerlValue *a, const PerlValue *b);
PerlValue *perl_repeat_str(const PerlValue *str, const PerlValue *n);

/* comparison – return PerlValue int 1/0 */
PerlValue *perl_num_eq(const PerlValue *a, const PerlValue *b);
PerlValue *perl_num_ne(const PerlValue *a, const PerlValue *b);
PerlValue *perl_num_lt(const PerlValue *a, const PerlValue *b);
PerlValue *perl_num_gt(const PerlValue *a, const PerlValue *b);
PerlValue *perl_num_le(const PerlValue *a, const PerlValue *b);
PerlValue *perl_num_ge(const PerlValue *a, const PerlValue *b);
PerlValue *perl_str_eq(const PerlValue *a, const PerlValue *b);
PerlValue *perl_str_ne(const PerlValue *a, const PerlValue *b);
PerlValue *perl_str_lt(const PerlValue *a, const PerlValue *b);
PerlValue *perl_str_gt(const PerlValue *a, const PerlValue *b);
PerlValue *perl_str_le(const PerlValue *a, const PerlValue *b);
PerlValue *perl_str_ge(const PerlValue *a, const PerlValue *b);

/* logical */
PerlValue *perl_not(const PerlValue *a);
PerlValue *perl_and(const PerlValue *a, const PerlValue *b);
PerlValue *perl_or(const PerlValue *a, const PerlValue *b);

/* I/O */
void perl_print(const PerlValue *v);
void perl_say(const PerlValue *v);
void perl_print_string(const char *s);
/* wantarray context peek */
int perl_current_wantarray_ctx(void);

/* increment / decrement (in-place, returns v) */
PerlValue *perl_inc(PerlValue *v);
PerlValue *perl_dec(PerlValue *v);

/* array support */
struct PerlHash;
struct PerlTie;
typedef struct PerlArray {
    PerlValue      **elems;
    long long        len;
    long long        cap;
    int              refcount; /* 0 = scope-managed (named @arr), >0 = anonymous refcounted ([]) */
    pthread_mutex_t *mu;       /* non-NULL when declared : shared */
    struct PerlBorrow *borrow; /* @_ of an aliasing call: caller cells it holds (D292) */
    struct PerlTie  *tie;      /* non-NULL while tied (TIEARRAY). Last field:
                                  codegen loads elems/len at fixed offsets. */
} PerlArray;

/* kind: 0 TIESCALAR, 1 TIEARRAY, 2 TIEHASH, 3 TIEHANDLE.
   args is (var, class, LIST...). Returns CLASS->TIExxx(LIST). */
/* Free a call's argument array except the element the callee returned. */
void perl_array_free_except(PerlArray *a, PerlValue *keep);
PerlArray *perl_unwrap_list_return_own(PerlValue *pv);
void perl_array_extend_take(PerlArray *dst, PerlArray *src);
int  perl_mortal_mark(void);
void perl_mortal_defer_args(PerlArray *a, PerlValue *keep);
void perl_mortal_free_to(int mark);
void perl_free_unless_returned(PerlValue *v, PerlValue *keep);
PerlValue *perl_tie(PerlArray *args, int kind);
/* Scalar tie (PV_FLAG_TIED). fetch refreshes the cell from FETCH and
   returns it; rmw_begin/end bracket ++/--/op= so the op sees one FETCH
   and ends with one STORE; perl_tied returns the tie object or undef. */
PerlValue *perl_tied_fetch(PerlValue *cell);
PerlValue *perl_tied_rmw_begin(PerlValue *cell);
void       perl_tied_rmw_end(PerlValue *cell, PerlValue *prev);
PerlValue *perl_tied(PerlValue *cell);
/* Tied arrays and hashes. args is (class, LIST...). Element cells handed
   out by a tied container carry PV_FLAG_TIED with an element proxy, so
   perl_assign / perl_inc on them STORE through the tie object. */
PerlValue *perl_tie_array(PerlArray *av, PerlArray *args);
PerlValue *perl_tie_hash(struct PerlHash *hv, PerlArray *args);
void       perl_untie_array(PerlArray *av);
void       perl_untie_hash(struct PerlHash *hv);
PerlValue *perl_tied_array(PerlArray *av);
PerlValue *perl_tied_hash(struct PerlHash *hv);
/* Whole-array read: refresh a tied array's cells (FETCHSIZE, FETCH each);
   returns av. Untied arrays are returned unchanged. */
PerlArray *perl_array_tie_sync(PerlArray *av);
/* Tie-aware (not memory(read)) variants used by codegen in tie programs. */
PerlValue *perl_array_get_ref_t(PerlArray *a, long long idx);
long long  perl_array_len_i64_t(PerlArray *a);
/* $#a = n (n is the new last index); exists $a[i]. */
void       perl_array_set_last(PerlArray *a, PerlValue *last);
int        perl_array_exists(PerlArray *a, long long idx);
/* scalar(keys %h): FIRSTKEY/NEXTKEY count on a tied hash. */
PerlValue *perl_hash_keys_count(struct PerlHash *h);
/* unshift @a, LIST: one UNSHIFT on a tied array. */
void       perl_array_unshift_list(PerlArray *a, PerlArray *vals);
/* Element count without tie dispatch (a fresh or synced list). */
PerlValue *perl_array_len_raw(PerlArray *a);
/* push_list_or_scalar that takes ownership of pv (no clone of a scalar). */
void       perl_array_push_list_or_scalar_take(PerlArray *dst, PerlValue *pv);
/* eval's stored result (owned by the eval), or a fresh undef when the body
   died before storing one. */
PerlValue *perl_eval_take(PerlValue *v);
void       perl_die_owned(PerlValue *msg, const char *filename, int line);
/* Scope cleanup stack: kind 0 scalar cell, 1 PerlArray, 2 PerlHash. */
long perl_cleanup_depth(void);
void perl_cleanup_push(void *p, int kind);
void perl_cleanup_truncate(long depth);
/* Refcounted lexical containers (closure-captured my @a / my %h). */
PerlValue *perl_ref_array_share(PerlArray *a);
PerlValue *perl_ref_hash_share(struct PerlHash *h);
void perl_ctr_share_init(void *ctr, int is_hash);
void perl_array_release(PerlArray *a);
void perl_hash_release(struct PerlHash *h);
PerlValue *perl_capture_temp(PerlValue *v);
PerlValue *perl_ref_array_counted(PerlArray *a);
PerlValue *perl_ref_hash_counted(struct PerlHash *h);
/* Program exit (D290): drop a main-program lexical (kind 0 scalar cell,
   1 array, 2 hash), then DESTROY every object still alive. */
void perl_main_lexical_drop(void *p, int kind);
void perl_global_destruct(void);
PerlValue *perl_get_dollar_pipe(void);   /* $| cell */
void perl_eval_capture_clear(PerlValue *v);
void *perl_evaldetach_track(void *list, PerlValue *closure, long long idx);
void perl_evaldetach_run(void *list);
/* @_ aliasing (D292): an argument array holding the caller's own cells */
void perl_array_push_borrow(PerlArray *args, PerlValue *cell);
void perl_arg_alias_aelem(PerlArray *args, PerlArray *av, long long idx);
void perl_args_alias_array(PerlArray *args, PerlArray *av);
void perl_arg_alias_helem(PerlArray *args, struct PerlHash *hv, PerlValue *key);
PerlValue *perl_args_finish(PerlArray *args, PerlValue *result);
PerlValue *perl_pick_by_ctx(int is_list, PerlValue *list, PerlValue *scalar);
PerlArray *perl_array_slice_cells(PerlArray *a, PerlArray *idxs);
void perl_local_hold_array(PerlArray *a);
void perl_local_hold_hash(struct PerlHash *h);
PerlArray *perl_hash_slice_cells(struct PerlHash *h, PerlArray *keys);
void perl_register_end(void (*fn)(void));
void perl_run_end_blocks(void);
/* A shared, immortal undef: a placeholder that is never freed or written. */
PerlValue *perl_ro_undef(void);
/* Deref an owned temp ref and release it when the container has another
   owner (refcount 0 = a named container, or >= 2); a sole owner keeps it. */
PerlArray *perl_deref_array_tmp(PerlValue *ref);
struct PerlHash *perl_deref_hash_tmp(PerlValue *ref);

/* list-context return helpers for wantarray */
PerlValue *perl_array_to_list_return(PerlArray *av); /* list ctx→LIST_RESULT; scalar→last elem */
PerlValue *perl_array_to_count_or_list(PerlArray *av); /* map/grep: list→LIST_RESULT; scalar→count */
PerlValue *perl_array_to_sort_return(PerlArray *av);   /* sort: list→LIST_RESULT; scalar→undef */
PerlArray *perl_unwrap_list_return(PerlValue *pv);   /* caller side: extract array from return */

PerlArray *perl_array_new(void);
PerlArray *perl_anon_array_new(void); /* like perl_array_new but refcount=1 (anonymous) */
long long perl_array_is_all_flat(PerlArray *av); /* 1 if all elems are FLAT_ARRAY */
void       perl_array_free(PerlArray *a);
void       perl_array_push_nc(PerlArray *a, PerlValue *v);  /* no-clone push; caller owns v */
void       perl_array_free_nc(PerlArray *a);                /* free array without freeing elements */
void       perl_array_make_shared(PerlArray *a); /* threads::shared: init mu */
void       perl_lock_array(PerlArray *a);        /* lock + push auto-unlock */
void       perl_array_push(PerlArray *a, PerlValue *v);
void       perl_array_push_capture(PerlArray *a, PerlValue *v);
PerlValue *perl_array_pop(PerlArray *a);
PerlValue *perl_array_get(PerlArray *a, long long idx);
PerlValue *perl_array_get_ref(PerlArray *a, long long idx); /* borrow: no clone, never free result */
void       perl_array_set(PerlArray *a, long long idx, PerlValue *v);
void       perl_array_set_loc(PerlArray *a, long long idx, PerlValue *v,
                              const char *file, int line);
void       perl_array_fill_undef(PerlArray *a, long long n);
/* Die before a store when idx is still negative after counting from the
   end. A read of that index is undef; a write is a catchable die. */
void       perl_array_check_store(PerlArray *a, long long idx,
                                  const char *file, int line);
/* D81: delete $a[i] / element of delete @a[...] — returns prior value,
   sets slot to undef, then trims trailing undefs (Perl's delete-on-array). */
PerlValue *perl_array_delete(PerlArray *a, long long idx);
/* D41: writable slot for $a[i], extending with undef if needed (local lvalue). */
PerlValue *perl_array_lvalue(PerlArray *a, long long idx);
PerlValue *perl_array_len(PerlArray *a);
double perl_array_len_f64(PerlArray *a);
long long  perl_array_len_i64(PerlArray *a); /* live length, no PV boxing */
void perl_array_clear(PerlArray *a);
void perl_array_replace(PerlArray *dst, PerlArray *src);
PerlArray *perl_repeat_list(PerlArray *src, PerlValue *n);
void       perl_array_sort_str(PerlArray *a);
void       perl_array_extend(PerlArray *dst, PerlArray *src);
void       perl_array_extend_nc(PerlArray *dst, PerlArray *src); /* borrow elems */
void       perl_array_extend_from(PerlArray *dst, PerlArray *src, long long start); /* dst += src[start..] */
PerlValue *perl_array_shift(PerlArray *a);
void       perl_array_unshift(PerlArray *a, PerlValue *v);
void       perl_print_array(PerlArray *a); /* print all elements with $, between them */
void       perl_print_array_fh(PerlValue *fh, PerlArray *a); /* fh variant */
void       perl_print_string_fh(PerlValue *fh, const char *s); /* fh variant of perl_print_string */

/* ── string builtins ─────────────────────────────────────────────────────── */
long long  perl_chomp(PerlValue *v);       /* remove trailing \n in-place, returns removed count */
long long  perl_chomp_array(PerlArray *a); /* chomp every element; returns total removed count */
PerlValue *perl_chop(PerlValue *v);        /* remove and return last character */
PerlValue *perl_chop_array(PerlArray *a);  /* chop every element; returns last removed char */
PerlValue *perl_length(PerlValue *v);
PerlValue *perl_substr2(PerlValue *str, PerlValue *off);
void perl_substr_replace(PerlValue *str, PerlValue *off, PerlValue *len, PerlValue *repl);
PerlValue *perl_substr3(PerlValue *str, PerlValue *off, PerlValue *len);
PerlValue *perl_join(PerlValue *sep, PerlArray *arr);
PerlArray *perl_split(PerlValue *sep, PerlValue *str, long long limit); /* D118: limit 0 = unbounded+trim, >0 = bounded, <0 = unbounded+no trim */

/* ── hash support ────────────────────────────────────────────────────────── */

#define PERL_HASH_BUCKETS 64

typedef struct PerlHashEntry {
    char                *key;
    PerlValue           *val;
    struct PerlHashEntry *next;
    int                  wide;  /* D299b: key has characters > 0xFF (UTF-8 bytes, flagged) */
} PerlHashEntry;

/* Hash::Util's lock_keys()/lock_keys_plus(): the set of key names allowed
   to exist, independent of which are currently present — deleting a
   legal key removes it from the live hash but NOT from `legal` (it
   becomes a "hidden" key, still writable to bring it back — confirmed
   against real Perl). `values_locked` is lock_hash()'s "every CURRENT
   value is also read-only" (separate from lock_value()'s per-value
   PV_FLAG_READONLY, which survives independently of this). */
typedef struct PerlHashLock {
    char    **legal;
    long long n, cap;
    int       values_locked;
    /* real Perl's hash_locked()/hash_unlocked() reflect ONLY whether keys
       are restricted (lock_keys/lock_keys_plus/lock_hash) — confirmed a
       hash with only lock_value() called on it (no key restriction) is
       still "unlocked". lock_value() alone still needs a PerlHashLock to
       exist (see hu_ensure_lock in runtime.c) purely as a place to seed
       `legal` for if key-locking is added later, so "the struct exists"
       and "keys are actually locked" must be tracked separately. */
    int       keys_locked;
} PerlHashLock;

typedef struct PerlHash {
    PerlHashEntry   *buckets[PERL_HASH_BUCKETS];
    long long        size;
    int              refcount; /* 0 = scope-managed (named %hash), >0 = anonymous refcounted ({}) */
    pthread_mutex_t *mu;       /* non-NULL when declared : shared */
    PerlHashLock    *lock;     /* NULL = unrestricted (the universal case) */
    struct PerlTie  *tie;      /* non-NULL while tied (TIEHASH) */
} PerlHash;

PerlHash *perl_hash_new(void);
PerlHash *perl_anon_hash_new(void); /* like perl_hash_new but refcount=1 (anonymous) */
void       perl_hash_free(PerlHash *h);
void       perl_hash_clear(PerlHash *h);
void       perl_hash_make_shared(PerlHash *h); /* threads::shared: init mu */
void       perl_lock_hash(PerlHash *h);        /* lock + push auto-unlock */

/* key is a PerlValue* — stringified internally */
PerlValue *perl_hash_get_sv(PerlHash *h, PerlValue *key);
PerlValue *perl_hash_get_sv_ref(PerlHash *h, PerlValue *key); /* borrow: no clone, never free result */
void       perl_hash_set_sv(PerlHash *h, PerlValue *key, PerlValue *val);
int        perl_hash_exists_sv(PerlHash *h, PerlValue *key);
PerlValue *perl_hash_delete_sv(PerlHash *h, PerlValue *key);
/* key is a C string literal — no strdup overhead */
PerlValue *perl_hash_get_str_ref(PerlHash *h, const char *key); /* borrow: no clone, never free result */
PerlValue *perl_hash_lvalue_str(PerlHash *h, const char *key);  /* writable: creates slot if missing */
PerlValue *perl_hash_lvalue_sv(PerlHash *h, PerlValue *key);
void       perl_hash_set_str(PerlHash *h, const char *key, PerlValue *val);
PerlValue *perl_hash_rmw_str(PerlHash *h, const char *key);
PerlValue *perl_postinc_old(const PerlValue *v);
PerlArray *perl_array_slice_cells_loc(PerlArray *a, PerlArray *idxs, const char *file, int line);
void perl_args_alias_hash(PerlArray *args, PerlHash *h);
PerlValue **perl_glob_scalar_slot(const char *name);
PerlValue *perl_getopt_configure(PerlArray *args);
void perl_warn_uninit(const char *var, const char *op, const char *file, int line);
void perl_warn_uninit_elem(int is_hash, const char *name, void *ctr, PerlValue *key,
                           int need_exists, const char *op, const char *file, int line);
void perl_warn_numeric(PerlValue *v, const char *op, const char *file, int line);
void perl_warn_msg(const char *msg, const char *file, int line);
void perl_us_alias_enter(PerlValue *elem);   /* D299f */
PerlValue *perl_list_util(const char *name, PerlArray *args, int warnMisc,
                          const char *file, int line);
void perl_us_alias_restore(PerlValue *old);
void perl_warn_fatal_next(void);
void perl_warn_recursion(const char *msg);
void perl_sprintf_warnctx(const char *op, const char *file, int line, int flags, int fatal);
void perl_warn_fh(PerlValue *fh, const char *op, const char *name, int lexical, const char *file, int line);
void perl_warn_odd_hash(PerlArray *list, int anon, const char *file, int line);
void perl_untie_warn(void *target, int kind, const char *file, int line);
PerlValue *perl_blockstatic_new_sv(void);
PerlValue *perl_blockstatic_take_sv(PerlValue **gv, int *taken, PerlValue *fresh);
void *perl_blockstatic_take_ctr(void **gv, int *taken, void *fresh, int is_hash);
void perl_blockstatic_pin(void *ctr, void *gvval, int is_hash);
PerlValue *perl_shared_clone(PerlValue *v);
PerlValue *perl_share(void *p, int kind);
PerlValue *perl_is_shared(void *p, int kind);
PerlValue *perl_array_lvalue_loc(PerlArray *a, long long idx, const char *file, int line);
PerlValue *perl_array_rmw_loc(PerlArray *a, long long idx, const char *file, int line);
PerlValue *perl_hash_rmw_sv(PerlHash *h, PerlValue *key);
PerlValue *perl_array_rmw(PerlArray *a, long long idx);
int        perl_hash_exists_str(PerlHash *h, const char *key);
PerlValue *perl_hash_delete_str(PerlHash *h, const char *key);

/* list operations */
PerlArray *perl_hash_keys(PerlHash *h);    /* returns new PerlArray* of key strings */
PerlArray *perl_hash_slice(PerlHash *h, PerlArray *keys); /* values for key list */
PerlArray *perl_array_slice(PerlArray *a, PerlArray *idxs); /* D114: elements for index list */
PerlArray *perl_hash_values(PerlHash *h);  /* returns new PerlArray* of values */
PerlValue *perl_hash_size(PerlHash *h);    /* returns int count of key-value pairs */

/* autovivification: ensure slot holds a ref of the right type, create if needed */
PerlHash  *perl_hash_autoviv_hash(PerlHash *h, const char *key);
PerlHash  *perl_hash_autoviv_hash_sv(PerlHash *h, PerlValue *key);
PerlArray *perl_hash_autoviv_array(PerlHash *h, const char *key);
PerlArray *perl_hash_autoviv_array_sv(PerlHash *h, PerlValue *key);
PerlHash  *perl_array_autoviv_hash(PerlArray *a, long long idx);
PerlArray *perl_array_autoviv_array(PerlArray *a, long long idx);
/* D50: scalar-ref-rooted autoviv — handle FLAT_ARRAY/FLOAT_PAIR safely.
 * slot points to the element pointer inside the parent container (or a
 * temporary slot the caller owns).  idx is the array index. */
PerlArray *perl_array_autoviv_array_from_scalar(PerlValue **slot, long long idx);
PerlHash  *perl_array_autoviv_hash_from_scalar(PerlValue **slot, long long idx);
/* D50: convenience helpers for intermediate chain levels. */
PerlArray *perl_array_autoviv_array_idx(PerlArray *parent, long long idx);
 PerlHash  *perl_hash_autoviv_hash_idx(PerlHash *parent, const char *key);
 /* D50: cross-type autoviv — array-index wanting hash, hash-key wanting array. */
 PerlHash  *perl_array_autoviv_hash_idx(PerlArray *parent, long long idx);
 PerlArray *perl_hash_autoviv_array_idx(PerlHash *parent, const char *key);
 /* PerlValue*-key variant. */
 PerlArray *perl_hash_autoviv_array_idx_sv(PerlHash *parent, PerlValue *key_pv);
 /* D50: read with autoviv — returns cloned element or undef. */
 PerlValue *perl_deref_array_auto(PerlValue *ref_pv, long long idx);

/* lvalue slice assignment */
void perl_hash_assign_slice(PerlHash *h, PerlArray *keys, PerlArray *vals);
void perl_array_assign_slice(PerlArray *a, PerlArray *indices, PerlArray *vals);

/* initialise hash from flat list (k1,v1,k2,v2,...) */
void       perl_hash_from_list(PerlHash *h, PerlArray *list);
void       perl_array_extend_hash(PerlArray *dst, PerlHash *h); /* append k,v pairs */
void       perl_array_push_list_or_scalar(PerlArray *dst, PerlValue *pv); /* unwrap LIST_RESULT or push scalar */

/* ── array manipulation ──────────────────────────────────────────────────── */
/* splice(@arr, off, len, repl) — removes/inserts elements, returns removed */
PerlArray *perl_splice(PerlArray *arr, PerlValue *off_pv, PerlValue *len_pv, PerlArray *repl);

/* ── environment / system ───────────────────────────────────────────────── */
PerlValue *perl_env_get(PerlValue *key);
void       perl_env_set(PerlValue *key, PerlValue *val);
/* D49: warn with optional file/line (for " at FILE line N." + $SIG{__WARN__}) */
void       perl_warn(PerlValue *msg, const char *filename, int line);
/* D49: process-wide %SIG hash ($SIG{__WARN__}, $SIG{__DIE__}, …) */
PerlHash  *perl_get_sig_hash(void);
PerlValue *perl_system(PerlValue *cmd);
PerlValue *perl_system_list(PerlArray *args);
PerlValue *perl_quotemeta_str(PerlValue *v);
PerlValue *perl_pod2usage(PerlArray *args);
PerlValue *perl_backtick(PerlValue *cmd);
/* D70: syscall() builtin */
PerlValue *perl_syscall(PerlValue *args);

/* W2: process / IPC / sockets */
PerlValue *perl_fork(void);
PerlValue *perl_wait_pid(void);
PerlValue *perl_waitpid(PerlValue *pid, PerlValue *flags);
PerlValue *perl_kill(PerlArray *args);
PerlValue *perl_exec(PerlArray *args);
void       perl_exit_n(PerlValue *code);
PerlValue *perl_getppid_val(void);
PerlValue *perl_getuid_val(void);
PerlValue *perl_getgid_val(void);
PerlValue *perl_geteuid_val(void);
PerlValue *perl_getegid_val(void);
PerlValue *perl_setsid_val(void);
PerlValue *perl_getpgrp_val(PerlValue *pid);
PerlValue *perl_setpgrp_val(PerlValue *pid, PerlValue *pgid);
PerlValue *perl_umask_val(PerlValue *mode);
PerlValue *perl_pipe_fh(PerlValue *r, PerlValue *w);
PerlValue *perl_socket_fh(PerlValue *fh, PerlValue *domain, PerlValue *type, PerlValue *proto);
PerlValue *perl_socketpair_fh(PerlValue *a, PerlValue *b, PerlValue *domain, PerlValue *type, PerlValue *proto);
PerlValue *perl_bind_fh(PerlValue *fh, PerlValue *addr);
PerlValue *perl_setsockopt_fh(PerlValue *fh, PerlValue *lvl, PerlValue *optname, PerlValue *optval);
PerlValue *perl_listen_fh(PerlValue *fh, PerlValue *backlog);
PerlValue *perl_connect_fh(PerlValue *fh, PerlValue *addr);
PerlValue *perl_accept_fh(PerlValue *new_fh, PerlValue *listen_fh);
PerlValue *perl_send_fh(PerlValue *fh, PerlValue *msg, PerlValue *flags);
PerlValue *perl_recv_fh(PerlValue *fh, PerlValue *buf, PerlValue *len, PerlValue *flags);
PerlValue *perl_shutdown_fh(PerlValue *fh, PerlValue *how);
PerlValue *perl_getsockname_fh(PerlValue *fh);
PerlValue *perl_getpeername_fh(PerlValue *fh);
PerlValue *perl_sysopen_fh(PerlValue *fh, PerlValue *path, PerlValue *mode, PerlValue *perms);
void perl_fpath_collect(PerlArray *dirs, PerlValue *pv);
PerlValue *perl_file_find(PerlValue *wanted, PerlArray *dirs, int depth_first);
PerlValue *perl_file_temp_template(PerlArray *args, int kind, int ctx);
PerlValue *perl_file_temp(PerlArray *args, int is_tempfile, int ctx);
PerlValue *perl_file_temp_tmpnam(void);
PerlValue *perl_storable_dclone(PerlValue *pv);
PerlValue *perl_storable_freeze(PerlValue *pv, int network);
PerlValue *perl_storable_thaw(PerlValue *blob);
PerlValue *perl_storable_store(PerlValue *pv, PerlValue *path, int network);
PerlValue *perl_storable_retrieve(PerlValue *path);
PerlValue *perl_json_encode(PerlValue *pv, PerlValue *opts);
PerlValue *perl_json_decode(PerlValue *json_str, PerlValue *opts);
PerlValue *perl_json_true(void);
PerlValue *perl_json_false(void);

/* Time::Piece / Time::Seconds (Tier 2, native) */
PerlValue *perl_time_piece_new(PerlValue *epoch_pv, long long is_local);
PerlValue *perl_time_piece_strptime(PerlValue *str_pv, PerlValue *fmt_pv);
PerlValue *perl_time_piece_method(PerlValue *obj, const char *m, PerlArray *args);
PerlValue *perl_tp_ovl_str(PerlValue *a);
PerlValue *perl_tp_ovl_add(PerlValue *a, PerlValue *b);
PerlValue *perl_tp_ovl_sub(PerlValue *a, PerlValue *b);
PerlValue *perl_tp_ovl_cmp(PerlValue *a, PerlValue *b);
PerlValue *perl_ts_new(double secs);
PerlValue *perl_time_seconds_method(PerlValue *obj, const char *m, PerlArray *args);

/* Text::CSV / Text::CSV_PP / Text::CSV_XS (Tier 2, native) */
PerlValue *perl_csv_new(PerlValue *class_pv, PerlValue *opts);
PerlValue *perl_csv_method(PerlValue *self, const char *m, PerlArray *args);

/* Hash::Util (Tier 2, native) */
void       perl_hu_lock_keys(PerlHash *h, PerlArray *names);
void       perl_hu_lock_keys_plus(PerlHash *h, PerlArray *names);
void       perl_hu_unlock_keys(PerlHash *h);
void       perl_hu_lock_hash(PerlHash *h);
void       perl_hu_unlock_hash(PerlHash *h);
void       perl_hu_lock_value(PerlHash *h, const char *key);
void       perl_hu_unlock_value(PerlHash *h, const char *key);
PerlValue *perl_hu_hash_locked(PerlHash *h);
PerlArray *perl_hu_legal_keys(PerlHash *h);
PerlArray *perl_hu_hidden_keys(PerlHash *h);
PerlHash  *perl_hu_hash_of(PerlValue *pv); /* hashref → PerlHash*; dies if not */
void       perl_hu_lock_hash_recurse(PerlHash *h);
void       perl_hu_unlock_hash_recurse(PerlHash *h);
PerlValue *perl_csv_function(PerlArray *args); /* Text::CSV::csv() */
PerlValue *perl_try_tiny(PerlArray *args, int wantarray);
PerlValue *perl_try_tiny_tag(PerlValue *block, const char *cls, PerlArray *rest, int wantarray);
PerlValue *perl_list_moreutils(const char *name, PerlArray *args);
PerlValue *perl_ansi_color(PerlArray *args, int colored);
PerlValue *perl_ansi_color_const(const char *name);
PerlValue *perl_ansi_color_const_args(const char *name, PerlArray *args); /* D154 */
PerlValue *perl_ansi_util(const char *name, PerlArray *args);  /* D154: uncolor/colorstrip/colorvalid */
PerlValue *perl_encode_call(const char *name, PerlArray *args);
PerlValue *perl_encode_method(PerlValue *obj, const char *m, PerlArray *args);

/* FindBin / Symbol / IPC::Open2/Open3 / IO::* / Socket / MIME::Base64 / Digest */
void       perl_findbin_init(const char *script_path);
PerlValue *perl_findbin_get(const char *which); /* Bin/Script/RealBin/RealScript/Dir */
PerlValue *perl_symbol_gensym(void);
PerlValue *perl_symbol_qualify(PerlValue *name, PerlValue *pkg);
PerlValue *perl_open3(PerlValue *to_chld, PerlValue *from_chld, PerlValue *err_chld,
                      PerlArray *cmd, int with_err);
PerlValue *perl_io_method(PerlValue *obj, const char *method, PerlArray *args);
PerlValue *perl_io_poll(PerlArray *args);  /* IO::Poll::_poll (D328) */
PerlValue *perl_socket_const(const char *name);
PerlValue *perl_socket_call(const char *name, PerlArray *args);
PerlArray *perl_socket_unpack_in(PerlValue *sa);  /* (port, addr) */
PerlArray *perl_socket_unpack_un(PerlValue *sa);  /* (path,) */
PerlValue *perl_b64_encode(PerlValue *data, PerlValue *eol);
PerlValue *perl_b64_decode(PerlValue *data);
PerlValue *perl_b64_encode_url(PerlValue *data);
PerlValue *perl_b64_decode_url(PerlValue *data);
PerlValue *perl_digest_call(const char *name, PerlArray *args);
PerlValue *perl_util_call(const char *name, PerlArray *args);
PerlArray *perl_util_options_list(PerlArray *args); /* D344: Mojo::Util::_options list ctx */
PerlValue *perl_digest_method(PerlValue *obj, const char *method, PerlArray *args);
void       perl_digest_free_pv(PerlValue *v);
void       perl_digest_retain(PerlValue *v);
/* Compress::Raw::Zlib native XS layer: refcount hooks for the blessed
   PERL_XS_PTR stream objects (deflateStream/inflateStream), mirroring the
   Digest pair. Called from perl_clone / perl_free / perl_assign. */
void       perl_zlib_free_pv(PerlValue *v);
void       perl_zlib_retain(PerlValue *v);
/* Sub::Util::set_subname — debug name only; returns its 2nd arg (the code
   ref) unchanged. */
PerlValue *perl_set_subname(PerlValue *name, PerlValue *code);
void       perl_autodie_enable(long long on);
int        perl_autodie_enabled(void);
PerlValue *perl_getopt_std(PerlValue *spec, PerlValue *dest, PerlArray *argv,
                           PerlValue *pkg, int is_getopts);
PerlArray *perl_parsewords(PerlValue *delim, PerlValue *keep, PerlArray *texts);
PerlValue *perl_file_compare(PerlValue *a, PerlValue *b);
PerlValue *perl_file_stat(PerlValue *path, int do_lstat);
PerlValue *perl_version_parse(PerlValue *s);
PerlValue *perl_ver_ovl_str(PerlValue *self);
PerlValue *perl_ver_ovl_cmp(PerlValue *a, PerlValue *b);
PerlValue *perl_http_tiny_new(PerlArray *args);
PerlValue *perl_wave45_method(PerlValue *obj, const char *method, PerlArray *args);
PerlValue *perl_stdlib_method(PerlValue *obj, const char *method, PerlArray *args);
PerlValue *perl_encode_qp(PerlValue *data, PerlValue *eol);
PerlValue *perl_decode_qp(PerlValue *data);
PerlValue *perl_tabs_expand(PerlArray *texts);
PerlValue *perl_tabs_unexpand(PerlArray *texts);
void       perl_open_pragma_std_utf8(void);
PerlValue *perl_cgi_new(PerlArray *args);
PerlValue *perl_cgi_call(const char *name, PerlArray *args);
PerlValue *perl_text_wrap(PerlValue *ip, PerlValue *xp, PerlArray *texts,
                          PerlValue *columns, PerlValue *sep, PerlValue *sep2,
                          PerlValue *huge, PerlValue *unexpand);
PerlValue *perl_text_fill(PerlValue *ip, PerlValue *xp, PerlArray *texts,
                          PerlValue *columns, PerlValue *sep, PerlValue *sep2,
                          PerlValue *huge, PerlValue *unexpand);
PerlValue *perl_make_path(PerlArray *dirs, PerlValue *opts, int ctx);
PerlValue *perl_remove_tree(PerlArray *dirs, PerlValue *opts, int ctx);
PerlValue *perl_fcopy(PerlValue *from, PerlValue *to, PerlValue *bufsize,
                      PerlValue *fromname, PerlValue *toname);
PerlValue *perl_fsyscopy(PerlValue *from, PerlValue *to, PerlValue *bufsize,
                         PerlValue *fromname, PerlValue *toname);
PerlValue *perl_fmove(PerlValue *from, PerlValue *to,
                      PerlValue *fromname, PerlValue *toname);
PerlValue *perl_sysseek_fh(PerlValue *fh, PerlValue *off, PerlValue *whence);
PerlValue *perl_sysread_fh(PerlValue *fh, PerlValue *buf, PerlValue *len, PerlValue *off);
PerlValue *perl_syswrite_fh(PerlValue *fh, PerlValue *buf, PerlValue *len, PerlValue *off);
PerlValue *perl_flock_fh(PerlValue *fh, PerlValue *op);
PerlValue *perl_vec_get(PerlValue *str, PerlValue *off, PerlValue *bits);
PerlValue *perl_vec_set(PerlValue *str, PerlValue *off, PerlValue *bits, PerlValue *val);
PerlValue *perl_select4(PerlValue *r, PerlValue *w, PerlValue *e, PerlValue *timeout);
PerlValue *perl_select_fh(PerlValue *newfh);
PerlValue *perl_fcntl_fh(PerlValue *fh, PerlValue *cmd, PerlValue *arg);
PerlValue *perl_ioctl_fh(PerlValue *fh, PerlValue *cmd, PerlValue *arg);
PerlValue *perl_dup_fd(PerlValue *fd);
PerlValue *perl_dup2_fd(PerlValue *oldfd, PerlValue *newfd);
void       perl_sig_poll(void);

/* ── command-line arguments ─────────────────────────────────────────────── */
void perl_errno_clear(void);
PerlArray *perl_init_argv(int argc, char **argv); /* call at program start; sets $0, returns @ARGV */
PerlValue *perl_get_dollar0(void);               /* returns stable $0 PerlValue* */
void perl_set_dollar0(const char *path);         /* $0 = script path (byte-parity with perl) */

/* Stage 45 (autopar): run a compiled counted-loop worker over disjoint
   contiguous ranges. fn receives the row-data pointer array (one entry per
   kernel row variable) and its [lo,hi) half-open index range. The pool is
   persistent (created lazily, at most PERLC_AUTOPAR_WORKERS threads, max
   16); bounds below PERLC_AUTOPAR_MIN (default 8192) or a 1-CPU host run
   the whole range on the calling thread — byte-identical semantics either
   way, since every chunk computes independent elements. */
typedef void (*perlc_autopar_fn)(void **rows, long long lo, long long hi);
void perl_autopar_run(perlc_autopar_fn fn, void **rows, long long bound);

/* Stage 46 (mappar): grep match mask + ordered gather. */
unsigned char *perl_mappar_mask_new(long long n);
void perl_mappar_mask_free(unsigned char *m);
void perl_mappar_mask_set(unsigned char *m, long long i);
void perl_mappar_grep_gather(PerlArray *out, PerlArray *in,
                             unsigned char *m, long long n);

/* Stage 46: variable-length map concat — one result array per chunk,
   keyed at the chunk's lo index; gather concatenates in order. */
void **perl_mappar_slots_new(long long n);
void perl_mappar_chunk_put(void **slots, long long lo, PerlArray *a);
void perl_mappar_concat_gather(PerlArray *out, void **slots, long long n);
void perl_mappar_slots_free(void **slots);

/* Stage 46: per-chunk die. Workers setjmp, record TLS $@ at the lowest
   dying index; the caller rethrows after the pool joins. */
void *perl_mappar_die_new(void);
void perl_mappar_die_record(void *slot, long long i);
int  perl_mappar_die_pending(void *slot);
void perl_mappar_die_raise(void *slot);
void perl_mappar_die_free(void *slot);

/* Stage 46: ordered i64 reduction — one partial per chunk at slots[lo];
   gather is the sum of those partials (zeros in unused slots). */
long long *perl_mappar_i64slots_new(long long n);
void perl_mappar_i64slots_put(long long *s, long long lo, long long v);
long long perl_mappar_i64slots_sum(long long *s, long long n);
void perl_mappar_i64slots_free(long long *s);

/* Stage 45 debug: per-row FK prelude certification inputs */
void perl_fk_cert_dbg(long long tag, long long flags, long long len,
                      long long bound, const char *row);
void perl_pv_dbg(const void *pv, const char *where); /* debug: PV tag + address */

/* ── file test operators ─────────────────────────────────────────────────── */
PerlValue *perl_filetest(int op, PerlValue *path);

/* ── file I/O ────────────────────────────────────────────────────────────── */
/* open($fh, mode, filename) or open($fh, "mode_and_filename") */
PerlValue *perl_open_fh(PerlValue *target, PerlValue *mode, PerlValue *filename);
PerlValue *perl_open2_fh(PerlValue *target, PerlValue *mode_file);
int        perl_close_fh(PerlValue *fh);   /* 1 = closed an open handle */
PerlValue *perl_readline(PerlValue *fh);
PerlArray *perl_readline_all(PerlValue *fh);
PerlValue *perl_readline_stdin(void);
PerlArray *perl_readline_all_stdin(void);
/* Diamond <> / <ARGV>: shift @ARGV, open each file, set $ARGV */
PerlValue *perl_readline_argv(void);
PerlArray *perl_readline_all_argv(void);
PerlValue *perl_get_dollar_argv(void);
void       perl_set_data_section(const char *s, long long n);
PerlValue *perl_get_data_fh(void);
void       perl_pv_flag_utf8(PerlValue *v);
void       perl_utf8_encode(PerlValue *v);
PerlValue *perl_utf8_decode(PerlValue *v);
PerlValue *perl_utf8_is_utf8(PerlValue *v);   /* utf8::is_utf8 — the flag as bool */
PerlValue *perl_utf8_upgrade(PerlValue *v);   /* utf8::upgrade — set flag, return UTF-8 len */
PerlValue *perl_utf8_downgrade(PerlValue *v); /* utf8::downgrade — flagged -> Latin-1 bytes */
void       perl_print_fh(PerlValue *fh, PerlValue *v);
void       perl_say_fh(PerlValue *fh, PerlValue *v);
PerlValue *perl_printf_fh(PerlValue *fh, PerlValue *fmt, PerlArray *args);
PerlValue *perl_eof_fh(PerlValue *fh);
void       perl_die(PerlValue *msg, const char *filename, int line);
PerlValue *perl_unlink_files(PerlArray *files);
PerlValue *perl_get_stdin(void);    /* returns stable STDIN PerlValue*  */
PerlValue *perl_get_stderr(void);   /* returns stable STDERR PerlValue* */
PerlValue *perl_get_stdout(void);   /* returns stable STDOUT PerlValue* */

/* ── sprintf / printf ────────────────────────────────────────────────────── */
PerlValue *perl_sprintf(PerlValue *fmt, PerlArray *args);
PerlValue *perl_printf(PerlValue *fmt, PerlArray *args);

/* ── pack / unpack ───────────────────────────────────────────────────────── */
PerlValue *perl_pack(PerlValue *fmt, PerlArray *args);
PerlValue *perl_unpack(PerlValue *fmt, PerlValue *str);
PerlArray *perl_unpack_to_array(PerlValue *fmt, PerlValue *str);

/* ── math builtins ───────────────────────────────────────────────────────── */
PerlValue *perl_abs_val(PerlValue *v);
PerlValue *perl_int_trunc(PerlValue *v);
PerlValue *perl_sqrt_val(PerlValue *v);

/* ── string case/conversion builtins ────────────────────────────────────── */
PerlValue *perl_uc_str(PerlValue *v);
PerlValue *perl_lc_str(PerlValue *v);
PerlValue *perl_ucfirst_str(PerlValue *v);
PerlValue *perl_lcfirst_str(PerlValue *v);
PerlValue *perl_index_str(PerlValue *str, PerlValue *sub, PerlValue *pos);
PerlValue *perl_rindex_str(PerlValue *str, PerlValue *sub, PerlValue *pos);
PerlValue *perl_chr_val(PerlValue *n);
PerlValue *perl_ord_val(PerlValue *s);
PerlValue *perl_hex_val(PerlValue *s);
PerlValue *perl_oct_val(PerlValue *s);

/* ── list ops ────────────────────────────────────────────────────────────── */
PerlArray *perl_reverse_array(PerlArray *a);    /* new array, reversed */
PerlValue *perl_reverse_str(PerlValue *s);      /* new string, reversed */
PerlArray *perl_sort_num_asc(PerlArray *a);     /* numeric ascending */
PerlArray *perl_sort_num_desc(PerlArray *a);    /* numeric descending */
PerlArray *perl_sort_str_asc(PerlArray *a);     /* string ascending (same as sort_str) */
PerlArray *perl_sort_str_desc(PerlArray *a);    /* string descending */

/* ── comparison returning -1/0/1 ─────────────────────────────────────────── */
PerlValue *perl_spaceship(PerlValue *a, PerlValue *b);  /* <=> */
PerlValue *perl_str_spaceship(PerlValue *a, PerlValue *b); /* cmp */

/* ── range ───────────────────────────────────────────────────────────────── */
PerlArray *perl_range(PerlValue *from, PerlValue *to);

/* ── regex (PCRE2) ───────────────────────────────────────────────────────── */
PerlValue *perl_regex_match(PerlValue *str, const char *pattern, const char *flags);
int        perl_regex_match_bool(PerlValue *str, const char *pattern, const char *flags);
PerlValue *perl_regex_match_g(PerlValue *str, const char *pattern, const char *flags);
int        perl_regex_match_g_bool(PerlValue *str, const char *pattern, const char *flags);
PerlArray *perl_regex_match_all(PerlValue *str, const char *pattern, const char *flags);
/* OR-in: amp=1 if this unit reads $&/`/', caps=1 if it reads $1.. or %+. */
void       perl_set_match_globals_needed(int amp, int caps);
/* D348: match-state snapshot stack — a sub call saves $1..$n / %+ / $& / $`
   / $' at entry and restores at exit (perl's dynamic scoping of the match
   globals).  See the regex section of runtime.c for the machinery. */
int        perl_match_save(void);          /* push live state; return depth */
void       perl_match_restore_to(int d);   /* unwind to depth d and apply it */
void       perl_match_free_all(void);      /* drop all snapshots (exit path) */
long long  perl_regex_subst(PerlValue *str, const char *pattern, const char *repl, const char *flags);
/* D235: /r — non-destructive. Returns the new string. Does not modify str. */
PerlValue *perl_regex_subst_r(PerlValue *str, const char *pattern, const char *repl, const char *flags);
/* D38c: s///e — eval_fn is called once per match with $1/$& already set;
   returns a PerlValue* whose stringification becomes the replacement.
   captures may be NULL (no outer lexical capture). */
typedef PerlValue *(*PerlSubstEvalFn)(void);
long long  perl_regex_subst_e(PerlValue *str, const char *pattern, const char *flags,
                              PerlSubstEvalFn eval_fn, PerlArray *captures);
PerlValue *perl_capture(long long n);
PerlArray *perl_split_regex(const char *pattern, const char *flags, PerlValue *str, long long limit); /* D118 */
PerlArray *perl_split_regex_pv(PerlValue *pat, const char *flags, PerlValue *str, long long limit); /* split /$pat/ */

/* ── references ──────────────────────────────────────────────────────────── */
PerlValue *perl_ref_scalar(PerlValue *v);
PerlValue *perl_ref_array(PerlArray *a);
PerlValue *perl_ref_hash(PerlHash *h);
PerlValue *perl_deref_scalar(PerlValue *ref);   /* returns (PerlValue*)ref->pval */
PerlArray *perl_deref_array(PerlValue *ref);
void       perl_mark_int_elems(PerlValue *v, long long bits);   /* D154: 1=first/all, 2=second */    /* returns (PerlArray*)ref->pval */
PerlArray *perl_deref_array_ro(PerlValue *ref); /* fast read-only variant, assumes REF_ARRAY */
PerlHash  *perl_deref_hash(PerlValue *ref);     /* returns (PerlHash*)ref->pval */
/* D105: promote a FLAT_ARRAY/FLOAT_PAIR value to a real REF_ARRAY in place
   (no-op for any other tag) before it's cloned into a second alias. */
void       perl_promote_ref_array(PerlValue *pv);
void       perl_array_promote_refs(PerlArray *a);
PerlValue *perl_ref_type(PerlValue *ref);       /* "SCALAR"/"ARRAY"/"HASH"/""   */

/* qr// compiled-pattern object (PERL_QR pval) */
typedef struct PerlQrRegex {
    char *pattern;
    char *flags;
    int   refcount; /* mirrors PerlClosure's wrapper-count pattern */
} PerlQrRegex;

/* ── code references ─────────────────────────────────────────────────────── */
typedef PerlValue *(*PerlSubFnCtx)(PerlArray *, int ctx);

/* PerlClosure is the heap object stored in PERL_CODE_REF pval */
typedef struct PerlClosure {
    PerlSubFnCtx   fn;
    PerlValue **captures;  /* D62: refcounted PerlValue* — see PV_CAPTURE_MASK */
    int         ncaptures;
    int         refcount;  /* # of live PerlValue wrappers whose pval points
                               here (mirrors PerlArray/PerlHash's refcount
                               pattern); always >=1 while reachable */
} PerlClosure;

PerlValue *perl_make_code_ref(PerlSubFnCtx fp);                     /* no captures */
PerlValue *perl_make_closure(PerlSubFnCtx fp, PerlArray *captures); /* with captures */
PerlValue *perl_call_code_ref(PerlValue *ref, PerlArray *args);
PerlValue *perl_get_current_code_ref(void); /* D124: __SUB__ inside a closure body */
PerlValue *perl_get_capture(long long idx);  /* returns capture[idx] during a closure call */

/* ── qr// compiled-pattern values ────────────────────────────────────────── */
PerlValue *perl_make_qr(const char *pattern, const char *flags);
const char *perl_qr_pattern(PerlValue *qr); /* NULL if not a QR */
const char *perl_qr_flags(PerlValue *qr);
/* $s =~ $var: QR-aware match dispatch (uses the QR's own pattern+flags;
   other operands are stringified). negate implements !~. */
PerlValue *perl_regex_match_sv(PerlValue *str, PerlValue *pattern_pv, int negate);
int        perl_regex_match_sv_bool(PerlValue *str, PerlValue *pattern_pv, int negate);
/* List-context non-/g match: capture LIST (empty = no match); sets $&,$1.. */
PerlArray *perl_regex_match_captures_list(PerlValue *str, const char *pattern,
                                          const char *flags);
int perl_value_is_qr(PerlValue *pv);
PerlValue *perl_deref_if_ref(PerlValue *pv);

/* ── OOP / bless / method dispatch ──────────────────────────────────────── */
PerlValue *perl_bless(PerlValue *ref, PerlValue *class_pv);
void       perl_register_method(const char *key, PerlSubFnCtx fn);
PerlValue *perl_call_named_sub(const char *name, PerlArray *args, int ctx);
/* D113: like perl_call_named_sub, but dies (matching real Perl's fatal
   "Undefined subroutine" error) instead of silently returning undef when
   no sub is registered under `name`. qualname is the fully-qualified
   name to use in the error message (may equal name). */
PerlValue *perl_call_named_sub_checked(const char *name, PerlArray *args, int ctx,
                                        const char *qualname, const char *file, int line);
/* D228: defined &NAME — true when a sub body is installed under that
   qualified name. Does not call it. */
int        perl_sub_defined(const char *name);
int        perl_sub_defined_sv(PerlValue *v);        /* D300 */
void       perl_register_native_defined(const char *blob);   /* D300 */
int        perl_sub_exists_sv(PerlValue *v);         /* D300 */
void       perl_register_declared_subs(const char *blob);    /* D300 */
/* D228: argument-less bareword. Calls the sub when one is installed
   under qual (BEGIN *NAME = sub), otherwise the bare word as a string. */
PerlValue *perl_bareword_or_call(const char *name, const char *qual,
                                  int ctx, const char *file, int line);
PerlValue *perl_get_or_create_global_scalar(const char *key); /* D58: process-wide package-scalar registry for --do-lib builds */
/* ── threads ─────────────────────────────────────────────────────────────── */
#include <pthread.h>
typedef struct PerlThread {
    pthread_t   pth;
    long long   tid;
    PerlValue  *result;    /* return value (set by thread before exit) */
    int         joined;
    int         detached;
} PerlThread;

PerlValue *perl_threads_create(PerlValue *code_pv, PerlArray *args);
PerlValue *perl_threads_join(PerlValue *thr_pv);    /* returns result PerlValue* */
void       perl_threads_detach(PerlValue *thr_pv);
PerlValue *perl_threads_tid(PerlValue *thr_pv);
PerlValue *perl_threads_self(void);
PerlArray *perl_threads_list(void);
void       perl_threads_yield(void);

PerlValue *perl_dispatch_method(PerlValue *obj, const char *method, PerlArray *args);
PerlValue *perl_dispatch_method_sv(PerlValue *obj, PerlValue *method_pv, PerlArray *args);
PerlArray *perl_hash_pairs_array(PerlValue *pv);
PerlValue *perl_dispatch_method_super(PerlValue *obj, const char *caller_pkg,
                                      const char *method, PerlArray *args);

/* ── inheritance ─────────────────────────────────────────────────────────── */
void       perl_set_isa(const char *child, const char *parent);

/* ── tr/// character translation ────────────────────────────────────────── */
/* returns count of characters translated (like Perl's tr return value) */
long long  perl_tr(PerlValue *str, const char *search, const char *replace, const char *flags);

/* ── local() dynamic save/restore ───────────────────────────────────────── */
int  perl_local_save_depth(void);              /* current save-stack depth */
void perl_local_save(PerlValue *pv);           /* save current state of *pv */
void perl_local_restore_to(int depth);         /* restore all saved since depth */
void perl_local_save_array(PerlArray **slot);  /* local @arr: save the slot */
void perl_local_save_hash(PerlHash **slot);    /* local %h: save the slot */
/* D350: `local $h{k}` / `local $a[i]` element save with a re-resolving
   restore — the entry remembers the container and the key (or the resolved
   index) and looks the current cell up on restore, so an in-scope element
   assignment (which frees and replaces the cell) or delete no longer leaves
   the save dangling. `cell` is the already-resolved lvalue cell. */
void perl_local_save_hash_elem(PerlHash *hv, PerlValue *key, PerlValue *cell);
void perl_local_save_array_elem(PerlArray *av, long long idx, PerlValue *cell);
/* `local @h{KEYS} [= VALUES]` — per-element save/restore (one stack entry
   per key; missing values localize to undef). */
void perl_local_save_hash_slice(PerlHash *hv, PerlArray *keys, PerlArray *vals);
/* `local @ENV{KEYS}` / `local $ENV{KEY} = VAL` — %ENV's storage is the OS
   environment; each element gets a LOCAL_ENV save-stack entry. */
void perl_local_save_env(PerlValue *key, PerlValue *val);
void perl_local_save_env_slice(PerlArray *keys, PerlArray *vals);

/* ── special global variables (Tier 2) ───────────────────────────────────── */
PerlValue *perl_get_dollar_dot(void);      /* $.  — current input line number  */
PerlValue *perl_get_dollar_comma(void);    /* $,  — output field separator     */
PerlValue *perl_get_dollar_bsl(void);      /* $\  — output record separator    */
PerlValue *perl_get_dollar_amp(void);      /* $&  — last successful regex match */
PerlValue *perl_get_dollar_prematch(void); /* D343: $` / ${^PREMATCH} */
PerlValue *perl_get_dollar_postmatch(void);/* D343: $' / ${^POSTMATCH} */
PerlValue *perl_get_dollar_question(void); /* $?  — last wait/system status    */
PerlValue *perl_get_dollar_quote(void);    /* D365: $"  — input field separator */
void       perl_print_sep(void);           /* print $, if defined              */
void       perl_print_sep_fh(PerlValue *fh);
void       perl_print_ors(void);           /* print $\ if defined              */
void       perl_print_ors_fh(PerlValue *fh);

/* ── POSIX functions ──────────────────────────────────────────────────────── */
PerlValue *perl_posix_floor(PerlValue *v);
PerlValue *perl_posix_ceil(PerlValue *v);
PerlValue *perl_posix_fmod(PerlValue *a, PerlValue *b);
PerlValue *perl_posix_strftime(PerlArray *args); /* (fmt, sec,min,hour,mday,mon,year,...) */
PerlValue *perl_posix_errno(void);
PerlValue *perl_posix_getcwd(void);
PerlValue *perl_posix_setlocale(PerlValue *category, PerlValue *locale);
PerlValue *perl_posix_localeconv(void);
PerlValue *perl_posix_wifexited(PerlValue *status);
PerlValue *perl_posix_wexitstatus(PerlValue *status);
PerlValue *perl_posix_wifsignaled(PerlValue *status);
PerlValue *perl_posix_wtermsig(PerlValue *status);
PerlValue *perl_posix_wifstopped(PerlValue *status);
PerlValue *perl_posix_wstopsig(PerlValue *status);
PerlValue *perl_posix_s_isreg(PerlValue *mode);  /* D165 */
PerlValue *perl_posix_s_isdir(PerlValue *mode);
PerlValue *perl_posix_s_ischr(PerlValue *mode);
PerlValue *perl_posix_s_isblk(PerlValue *mode);
PerlValue *perl_posix_s_isfifo(PerlValue *mode);
PerlValue *perl_posix_s_islnk(PerlValue *mode);
PerlValue *perl_posix_s_issock(PerlValue *mode);
PerlValue *perl_posix_creat(PerlValue *path, PerlValue *mode);

/* ── Scalar::Util functions ───────────────────────────────────────────────── */
PerlValue *perl_su_blessed(PerlValue *v);
PerlValue *perl_su_reftype(PerlValue *v);
PerlValue *perl_su_looks_like_number(PerlValue *v);

/* ── Carp functions ───────────────────────────────────────────────────────── */
void       perl_carp_croak(PerlArray *args);   /* die with caller location    */
void       perl_carp_carp(PerlArray *args);    /* warn with caller location   */

/* Getopt::Long: args is the raw GetOptions(...) call arguments (spec
   strings and ref targets, in order, optionally a leading %opt hashref);
   argv_arr is the live @ARGV array, mutated in place to remove every
   recognized option. Returns a boxed 1/0. */
PerlValue *perl_getopt_long(PerlArray *args, PerlArray *argv_arr);

/* Data::Dumper: args is the raw Dumper(...) call arguments; sortKeysFlag
   is the current value of $Data::Dumper::Sortkeys if codegen found one in
   scope (NULL/undef otherwise). Returns the full
   "$VAR1 = ...;\n$VAR2 = ...;\n" text as one string. */
PerlValue *perl_dumper(PerlArray *args, PerlValue *sortKeysFlag);

/* File::Basename */
PerlValue *perl_basename(PerlValue *pathPV, PerlArray *suffixes);
PerlValue *perl_dirname(PerlValue *pathPV);
PerlArray *perl_fileparse(PerlValue *pathPV, PerlArray *suffixes);

/* ── Cwd / Sys::Hostname / File::Spec / Time::Local (Tier 1, native) ──────── */
PerlValue *perl_getcwd(void);                  /* Cwd::getcwd / cwd / fastcwd   */
PerlValue *perl_abs_path(PerlValue *pathPV);   /* Cwd::abs_path / fast_abs_path */
PerlValue *perl_realpath(PerlValue *pathPV);   /* Cwd::realpath (= abs_path)    */
PerlValue *perl_hostname(void);                /* Sys::Hostname::hostname       */
PerlValue *perl_which(PerlValue *name);        /* File::Which::which  (scalar: first match/undef) */
PerlArray *perl_where(PerlValue *name);        /* File::Which::where  (list: every match)         */
PerlValue *perl_uri_escape(PerlValue *text, PerlValue *patn);      /* URI::Escape::uri_escape      */
PerlValue *perl_uri_escape_utf8(PerlValue *text, PerlValue *patn); /* URI::Escape::uri_escape_utf8 */
PerlValue *perl_uri_unescape(PerlValue *text);                    /* URI::Escape::uri_unescape    */

/* ── Test::More (native) ───────────────────────────────────────────────── */
void       perl_tm_set_plan(long long n, const char *file, int line);     /* `use Test::More tests => N;` */
PerlValue *perl_tm_ok(PerlValue *cond, PerlValue *name, const char *file, int line);
PerlValue *perl_tm_is(PerlValue *got, PerlValue *expected, PerlValue *name, const char *file, int line);
PerlValue *perl_tm_isnt(PerlValue *got, PerlValue *expected, PerlValue *name, const char *file, int line);
PerlValue *perl_tm_like(PerlValue *str, PerlValue *pat, PerlValue *name, const char *file, int line);
PerlValue *perl_tm_unlike(PerlValue *str, PerlValue *pat, PerlValue *name, const char *file, int line);
PerlValue *perl_tm_cmp_ok(PerlValue *got, PerlValue *op, PerlValue *expected, PerlValue *name, const char *file, int line);
PerlValue *perl_tm_pass(PerlValue *name, const char *file, int line);
PerlValue *perl_tm_fail(PerlValue *name, const char *file, int line);
void       perl_tm_diag(PerlArray *args);
void       perl_tm_note(PerlArray *args);
void       perl_tm_done_testing(PerlValue *countArg, const char *file, int line);
PerlValue *perl_tm_subtest(PerlValue *namePV, PerlValue *coderef, const char *file, int line);

/* File::Spec (Unix semantics, faithful to File::Spec::Unix 3.95's
   pure-text algorithms) */
PerlValue *perl_fspec_canonpath(PerlValue *pathPV);
PerlValue *perl_fspec_catdir(PerlArray *args);
PerlValue *perl_fspec_catfile(PerlArray *args);
PerlArray *perl_fspec_splitpath(PerlValue *pathPV, PerlValue *nofilePV);
PerlArray *perl_fspec_splitdir(PerlValue *dirPV);
PerlValue *perl_fspec_catpath(PerlArray *args);
PerlValue *perl_fspec_rel2abs(PerlValue *pathPV, PerlValue *basePV);
PerlValue *perl_fspec_abs2rel(PerlValue *pathPV, PerlValue *basePV);
PerlValue *perl_fspec_curdir(void);
PerlValue *perl_fspec_updir(void);
PerlValue *perl_fspec_rootdir(void);
PerlValue *perl_fspec_devnull(void);
PerlValue *perl_fspec_tmpdir(void);
PerlValue *perl_fspec_file_name_is_absolute(PerlValue *pathPV);
PerlArray *perl_fspec_no_upwards(PerlArray *args);
PerlValue *perl_fspec_join(PerlArray *args);      /* = catfile */
PerlValue *perl_fspec_case_tolerant(void);        /* returns 0 */
PerlArray *perl_fspec_path(void);                 /* split $ENV{PATH} on ':'  */

/* Time::Local (year-munging/range-check rules probed byte-for-byte
   against Time::Local 1.35 — see TESTS.md) */
PerlValue *perl_timegm(PerlArray *args);
PerlValue *perl_timelocal(PerlArray *args);
PerlValue *perl_timegm_nocheck(PerlArray *args);
PerlValue *perl_timelocal_nocheck(PerlArray *args);
PerlValue *perl_timegm_modern(PerlArray *args);
PerlValue *perl_timelocal_modern(PerlArray *args);
PerlValue *perl_timegm_posix(PerlArray *args);
PerlValue *perl_timelocal_posix(PerlArray *args);

/* ── file I/O extras ──────────────────────────────────────────────────────── */
PerlValue *perl_seek_fh(PerlValue *fh, PerlValue *off, PerlValue *whence);
PerlValue *perl_tell_fh(PerlValue *fh);
PerlValue *perl_binmode_fh(PerlValue *fh, PerlValue *layer);

/* ── filesystem stat / glob ───────────────────────────────────────────────── */
PerlArray *perl_stat_path(PerlValue *v);
PerlArray *perl_lstat_path(PerlValue *v);
PerlArray *perl_glob_val(PerlValue *pattern);
PerlArray *perl_bsd_glob_val(PerlValue *pattern, PerlValue *flagsArg); /* D157: File::Glob::bsd_glob */
typedef struct PerlGlobIterState PerlGlobIterState;
PerlValue *perl_glob_val_scalar(PerlValue *patternVal, PerlGlobIterState **slot); /* D164 */

/* ── Tier 3 file / misc builtins ────────────────────────────────────────── */
PerlValue *perl_read_fh(PerlValue *fh, PerlValue *buf_pv, PerlValue *nbytes, PerlValue *offset);
PerlValue *perl_fileno_fh(PerlValue *fh);
PerlValue *perl_truncate_fh(PerlValue *fh_or_path, PerlValue *len);
PerlArray *perl_each_hash(PerlHash *h);        /* returns [key,val] or empty [] */
PerlValue *perl_pos_str(PerlValue *pv);        /* pos($str) — last match pos */
PerlValue *perl_getpid(void);                  /* getpid() */
PerlValue *perl_get_os_name(void);             /* $^O — "linux" */
PerlValue *perl_get_perl_version(void);        /* $^V stringified as 5.x.y */
PerlValue *perl_get_dollar_rbracket(void);     /* D175: $] — oldstyle decimal version */
PerlValue *perl_get_dollar_plus(void);         /* bare $+ — last paren match */
PerlValue *perl_resolve_glob_io(PerlValue *v); /* *{EXPR}{IO} — deref-glob form */

/* ── UNIVERSAL isa / can ──────────────────────────────────────────────────── */
PerlValue *perl_isa_check(PerlValue *obj, PerlValue *class_pv);
PerlValue *perl_can_check(PerlValue *obj, PerlValue *method_pv);

/* ── time / randomness / process ────────────────────────────────────────── */
PerlValue *perl_rand_val(PerlValue *max);       /* rand [max] — float [0,max) */
PerlValue *perl_srand_val(PerlValue *seed);     /* srand [seed]: returns the seed */
double     perl_drand01(void);                  /* D299h: perl's generator */
PerlValue *perl_formline(PerlArray *args, int warnNum, const char *file, int line);   /* D299h */
PerlValue *perl_write(PerlValue *fh, const char *name, const char *pkg, const char *file, int line);
PerlValue *perl_fmtvar_cell(int code);
PerlHash *perl_cell_autoviv_hash(PerlValue *cell);
PerlArray *perl_cell_autoviv_array(PerlValue *cell);
void perl_warn_inc(PerlValue *v, const char *op, const char *file, int line);
PerlValue *perl_open_pipe_list(PerlValue *target, PerlValue *mode_pv, PerlArray *argv_av);
PerlValue *perl_get_fmt_name(void); PerlValue *perl_get_fmt_top(void);
PerlValue *perl_get_fmt_page(void); PerlValue *perl_get_fmt_len(void);
PerlValue *perl_get_fmt_left(void); PerlValue *perl_get_fmt_chop(void);
PerlValue *perl_get_fmt_accum(void); PerlValue *perl_get_fmt_ff(void);
PerlValue *perl_time_val(void);                 /* time() — epoch seconds */
PerlArray *perl_localtime_val(PerlValue *t);    /* localtime — 9-element list */
PerlArray *perl_gmtime_val(PerlValue *t);       /* gmtime — 9-element list */
PerlValue *perl_scalar_gmtime(PerlValue *t);    /* scalar gmtime — ctime string */
PerlValue *perl_scalar_localtime(PerlValue *t); /* scalar localtime — ctime string */
PerlValue *perl_sleep_val(PerlValue *secs);     /* sleep — returns actual secs slept */
PerlValue *perl_alarm_val(PerlValue *secs);     /* alarm — returns prev alarm value */

/* ── Time::HiRes (D30, built-in) ──────────────────────────────────────────── */
PerlValue *perl_hires_time(void);                       /* time() — fractional epoch seconds */
PerlArray *perl_hires_gettimeofday_list(void);           /* list ctx: (sec, usec) */
PerlValue *perl_hires_gettimeofday_scalar(void);         /* scalar ctx: fractional seconds */
PerlValue *perl_hires_sleep(PerlValue *secs);            /* fractional seconds; returns actual secs slept */
PerlValue *perl_hires_usleep(PerlValue *usecs);          /* microseconds; returns actual usecs slept */
PerlValue *perl_hires_tv_interval(PerlValue *t0ref, PerlValue *t1ref); /* elapsed seconds between two gettimeofday refs */
PerlValue *perl_hires_clock_gettime(PerlValue *clockid);          /* fractional seconds for a CLOCK_* id */
PerlValue *perl_hires_clock_monotonic(void);                      /* CLOCK_MONOTONIC constant */
PerlValue *perl_hires_clock_realtime(void);                       /* CLOCK_REALTIME constant */

/* ── List::Util ───────────────────────────────────────────────────────────── */
PerlValue *perl_sum_list(PerlArray *a);         /* sum LIST — undef if empty */
PerlValue *perl_min_list(PerlArray *a);         /* min LIST — undef if empty */
PerlValue *perl_max_list(PerlArray *a);         /* max LIST — undef if empty */
/* opt_strat 19: parallel sum/min/max over an all-int list. The runtime reads
   the array length itself and branches on PERLC_AUTOPAR_MIN before fanning
   out. Same result type as the sequential fold (sum→int, min/max→float). */
PerlValue *perl_sum_list_par(PerlArray *a);
PerlValue *perl_min_list_par(PerlArray *a);
PerlValue *perl_max_list_par(PerlArray *a);
PerlArray *perl_uniq_list(PerlArray *a);        /* uniq LIST — keeps first occurrence of each distinct value, anywhere in the list (D69: NOT consecutive-only, that was the bug) */

/* ── sort with custom comparator ─────────────────────────────────────────── */
typedef long long (*PerlSortCmpFn)(PerlValue *, PerlValue *);
/* captures: outer-scope variables the comparator body closes over (D61),
   installed via the same s_current_captures/perl_get_capture mechanism a
   closure's body already uses — may be NULL/empty for a comparator that
   captures nothing. */
PerlArray *perl_sort_custom(PerlArray *a, PerlSortCmpFn cmp, PerlArray *captures); /* sort copy of a */
/* Closed (pure $a/$b) comparator: same copy+stable-merge as perl_sort_custom,
   and at bound >= PERLC_AUTOPAR_MIN fans out on the Stage-45 pool. Impure
   comparators (push, I/O, writes) stay on perl_sort_custom. Knob:
   PERLC_OPT_DISABLE=sortpar (also off with autopar). */
PerlArray *perl_sort_custom_par(PerlArray *a, PerlSortCmpFn cmp, PerlArray *captures);

/* ── directory I/O ───────────────────────────────────────────────────────── */
PerlValue *perl_opendir_fh(PerlValue *target, PerlValue *path);
PerlValue *perl_readdir(PerlValue *dh);      /* scalar: one entry or undef */
PerlArray *perl_readdir_all(PerlValue *dh);  /* list: all remaining entries */
PerlValue *perl_closedir_fh(PerlValue *dh);  /* 1 / undef */

/* ── filesystem ops ──────────────────────────────────────────────────────── */
PerlValue *perl_chdir(PerlValue *path);
PerlValue *perl_mkdir_op(PerlValue *path, PerlValue *mode);  /* mode may be undef → 0777 */
PerlValue *perl_rmdir_op(PerlValue *path);
PerlValue *perl_rename_op(PerlValue *oldp, PerlValue *newp);
PerlValue *perl_chmod_op(PerlValue *mode, PerlArray *files);

/* ── special global variables ────────────────────────────────────────────── */
PerlValue *perl_get_input_sep(void);           /* $/ — input record separator (stable ptr) */
PerlValue *perl_get_dollar_bang(void);         /* $! — errno string */
void       perl_set_dollar_bang(PerlValue *v); /* $! = N — sets real OS errno */
typedef PerlValue *(*PerlSubFnCtx)(PerlArray *, int); /* fn(args, ctx) */

int perl_push_wantarray(int ctx);
int perl_pop_wantarray(void);
PerlValue *perl_wantarray(void);
PerlArray *perl_caller(int level);             /* caller(N) — returns (pkg,file,line) at N levels up */
PerlValue *perl_get_plus_hash(void);
PerlValue *perl_plus_hash_get(PerlValue *key);
PerlArray *perl_plus_hash_keys(void);
void perl_clear_named_captures(void);

/* ── eval / exception handling ───────────────────────────────────────────── */
/* codegen allocates jmp_buf on stack and calls setjmp directly;
   perl_eval_push/pop manage the eval stack of jmp_buf pointers */
#include <setjmp.h>
void       perl_eval_push(jmp_buf *jb); /* push caller's jmp_buf onto eval stack */
void       perl_eval_pop(void);          /* pop after eval completes */
PerlValue *perl_get_dollar_at(void);   /* returns stable $@ PerlValue* */
PerlValue *perl_get_dollar_under(void); /* W29: stable global $_ cell */

/* ── caller() call stack ─────────────────────────────────────────────────── */
void perl_push_call_frame(const char *pkg, const char *file, int line);
void perl_pop_call_frame(void);
void perl_current_call_frame(const char **file, int *line); /* croak location */
void perl_die_croak(const char *fmt, ...); /* printf-formatted die */
PerlArray *perl_caller(int level);

/* ── local @arr / local %hash ───────────────────────────────────────────── */
void perl_local_save_array(PerlArray **slot);
void perl_local_save_hash(PerlHash  **slot);

/* ── AUTOLOAD ────────────────────────────────────────────────────────────── */
PerlValue *perl_get_autoload_name(void);   /* returns stable $AUTOLOAD PV* */

/* ── pos() write ─────────────────────────────────────────────────────────── */
void perl_set_pos_str(PerlValue *pv, PerlValue *pos);

/* ── runtime require ─────────────────────────────────────────────────────── */
void       perl_inc_push(const char *dir);
void       perl_inc_load_env(void);
void       perl_inc_load_defaults(void);
PerlValue *perl_runtime_require(const char *modname);
void       perl_req_mark(const char *name); /* compile-time %INC, state 2 */
PerlValue *perl_do_file(PerlValue *path_pv);
void       perl_do_lib_cleanup(void);  /* D24: dlclose() do'd shared libraries */

/* ── XS / FFI ────────────────────────────────────────────────────────────── */
PerlValue *perl_xs_load_library(PerlValue *libname_pv);
PerlValue *perl_xs_call_dynamic(PerlValue *libname_pv, PerlValue *funcname_pv,
                                PerlValue *signature_pv, PerlArray *args);

/* ── DynaLoader-compatible FFI (phase 2) ─────────────────────────────────── */
PerlValue *perl_dl_load_file(PerlValue *path_pv, PerlValue *flags_pv);
PerlValue *perl_dl_find_symbol(PerlValue *libref_pv, PerlValue *sym_pv);
PerlValue *perl_dl_install_xsub(PerlValue *name_pv, PerlValue *symref_pv);
PerlValue *perl_dl_error(void);
PerlValue *perl_dl_bootstrap(PerlValue *module_pv, PerlValue *version_pv);
void       perl_dl_cleanup(void);

/* ── DBI/SQLite integration ──────────────────────────────────────────────── */
/* SQLite database handle */
typedef struct PerlDBIHandle {
    void *db; /* SQLite database handle */
    char *dbname;
    int is_connected;
    int refcount;
    char *last_error;
} PerlDBIHandle;

typedef struct PerlDBIStatement {
    void *stmt;              /* sqlite3_stmt* */
    PerlDBIHandle *dbh;
    int done;
    int rows_affected;
    int refcount;
    char *last_error;
} PerlDBIStatement;

/* Database connection */
PerlValue *perl_dbi_connect(PerlValue *dsn, PerlValue *username, PerlValue *password);
PerlValue *perl_dbi_disconnect(PerlValue *dbh);
PerlValue *perl_dbi_prepare(PerlValue *dbh, PerlValue *sql);
PerlValue *perl_dbi_execute(PerlValue *sth, PerlArray *params);
PerlValue *perl_dbi_fetch(PerlValue *sth);
PerlValue *perl_dbi_fetchall(PerlValue *sth);
PerlValue *perl_dbi_rows(PerlValue *sth);
PerlValue *perl_dbi_commit(PerlValue *dbh);
PerlValue *perl_dbi_rollback(PerlValue *dbh);
PerlValue *perl_dbi_error(PerlValue *dbh);

/* ── program cleanup (free shared-mutex side-table, named-captures hash, etc.) */
void perl_cleanup(void);

/* string eval EXPR — compile via --eval-lib (outer `my` cells are passed
   through the eval pad; constant strings without new subs are inlined by
   codegen into EvalBlock). */
PerlValue *perl_eval_string(PerlValue *code_pv);

/* Eval pad: host codegen dumps in-scope `my` cells before perl_eval_string;
   --eval-lib codegen binds free names onto those same cells. */
void       perl_eval_pad_begin(void);
void       perl_eval_pad_add_scalar(const char *name, PerlValue *cell);
void       perl_eval_pad_add_array(const char *name, PerlArray *av);
void       perl_eval_pad_add_hash(const char *name, PerlHash *hv);
void       perl_eval_pad_clear(void);
void       perl_eval_pad_pin(void); /* extra capture bump; not released on clear */
PerlValue *perl_eval_pad_get_scalar(const char *name);
PerlArray *perl_eval_pad_get_array(const char *name);
PerlHash  *perl_eval_pad_get_hash(const char *name);
PerlValue *perl_eval_pad_get_scalar_or_undef(const char *name);
PerlArray *perl_eval_pad_get_array_or_new(const char *name);
PerlHash  *perl_eval_pad_get_hash_or_new(const char *name);

/* typeglob slots — *foo = \$x / \@a / \%h share the pointed-to cell */
void       perl_glob_assign(const char *name, PerlValue *rhs);
/* D192: computed typeglob. namepv is stringified (a leading '*' is
   skipped). A CODE ref is installed latest-wins, keeping the closure
   (captures included). Other ref tags use perl_glob_assign. pkg is the
   compile-time package used when the name has no '::'. */
void       perl_glob_assign_sv(PerlValue *namepv, PerlValue *rhs, const char *pkg);
/* Call the dynamic sub registered under name, else direct(args, ctx).
   direct is the compile-time PerlSubFnCtx (may be NULL). */
PerlValue *perl_call_sub_maybe_dynamic(const char *name, PerlSubFnCtx direct,
                                        PerlArray *args, int ctx);
/* \&{EXPR}: dynamic table first (cloned, caller owns it), else the
   latest method-table entry wrapped as a code ref, else undef. */
PerlValue *perl_code_ref_by_name(PerlValue *namepv);
/* Stringify a computed typeglob: *pkg::name, or *qual::name when the
   runtime string already contains '::'. */
PerlValue *perl_dyn_glob_name(PerlValue *namepv, const char *pkg);
void       perl_glob_set_scalar(const char *name, PerlValue *cell);
void       perl_glob_set_array(const char *name, PerlArray *av);
void       perl_glob_set_hash(const char *name, PerlHash *hv);
PerlValue *perl_glob_get_scalar(const char *name);
PerlArray *perl_glob_get_array(const char *name);
PerlHash  *perl_glob_get_hash(const char *name);
PerlValue *perl_ref_hash_symbolic(PerlValue *v, const char *curPkg); /* D367: \%$name / \%{EXPR} */
PerlValue *perl_ref_array_symbolic(PerlValue *v, const char *curPkg); /* D368: \@{EXPR} / \@scalar */
PerlArray **perl_glob_array_slot(const char *name);
PerlHash  **perl_glob_hash_slot(const char *name);
void       perl_glob_copy(const char *dst, const char *src);
void       perl_glob_set_io(const char *name, PerlValue *cell);
PerlValue *perl_glob_get_io(const char *name);
PerlValue *perl_glob_slot(const char *name, const char *slot);

/* D96: compound-assign on a 2D array element where the inner row may be
   FLAT_ARRAY or REF_ARRAY.  Re-reads the row PV's tag/pval to avoid using a
   stale flat-row cache (the row may have been lazy-converted by an earlier read
   in the same loop body).  op: 0=+,1=-,2=*,3=/.  Returns the boxed result. */
 PerlValue *perl_flat_row_op_assign(PerlValue *row_pv, long long idx,
                                    PerlValue *rhs_pv, int op,
                                    const char *dfile, int dline);
 /* D98: set one element in a 2D row that may be FLAT_ARRAY, CPLX_ROW, or
    REF_ARRAY.  Keeps FLAT_ARRAY rows flat (writes the numified value into
    the backing double[] in bounds).  A FLOAT_PAIR store into an empty or
    all-pair row packs it as CPLX_ROW.  Clones v. */
 PerlValue *perl_array_set_row(PerlValue *row_pv, long long idx, PerlValue *v);
 /* D98: ensure parent[idx] holds an array ref, creating one only if missing/
    undef — but (unlike perl_array_autoviv_array_idx) it does NOT convert an
    existing FLAT_ARRAY/FLOAT_PAIR row to a REF_ARRAY, preserving the "all rows
    flat" invariant the 2D read fast-path relies on.  Returns void. */
 void perl_array_ensure_slot(PerlArray *parent, long long idx);

/* ── operator overloading (use overload) ─────────────────────────────────── */
/* Register an overload for a class.  op is the Perl overload key (e.g. "+",
   "*", "/", "%", "**", "-", "<=>", "cmp", "\"\"", "0+", "bool", "neg").
   method is the fully-qualified method name to call. */
void perl_register_overload(const char *class_name, const char *op,
                            const char *method);

/* ── Math::BigInt (D97) — built-in using mini-gmp, zero external dependency */
PerlValue *perl_bigint_new(PerlValue *arg);
/* D103: an UNBLESSED auto-BigInt from a decimal literal beyond INT64_MAX
   but within UINT64_MAX (real Perl's own IV->UV literal promotion range).
   Distinct from a declared Math::BigInt (perl_bigint_new) — see the D103
   comment block above perl_add in runtime.c for the full rationale. */
PerlValue *perl_bigint_from_decstr_unblessed(const char *decimal);
PerlValue *perl_bigint_bmul(PerlValue *self, PerlValue *other);
PerlValue *perl_bigint_badd(PerlValue *self, PerlValue *other);
PerlValue *perl_bigint_bsub(PerlValue *self, PerlValue *other);
PerlValue *perl_bigint_bcmp(PerlValue *self, PerlValue *other);
PerlValue *perl_bigint_numify(PerlValue *self);
PerlValue *perl_bigint_ovl_add(PerlValue *lhs, PerlValue *rhs);
PerlValue *perl_bigint_ovl_sub(PerlValue *lhs, PerlValue *rhs);
PerlValue *perl_bigint_ovl_mul(PerlValue *lhs, PerlValue *rhs);
PerlValue *perl_bigint_ovl_div(PerlValue *lhs, PerlValue *rhs);
PerlValue *perl_bigint_ovl_cmp(PerlValue *lhs, PerlValue *rhs);
PerlValue *perl_bigint_ovl_str(PerlValue *self);
PerlValue *perl_bigint_ovl_neg(PerlValue *self);

/* Note: runtime require/do of dynamic files now also set $@ + return undef.
   Compile-time 'use' and static 'require' are still inlined by the driver. */

/* ── Native constants (Fcntl/POSIX/Errno, generated table) ────────────────── */
/* Zero-arg constant call "Fcntl::SEEK_SET"-style: returns the integer
   value; unknown names die like the real XS AUTOLOAD's invalid-macro
   croak. */
PerlValue *perl_native_constant(const char *qualifiedName);

/* ── Config (native module) ──────────────────────────────────────────────── */
PerlValue *perl_config_get(PerlValue *keyPV);
/* C-string lookup of one Config key. NULL when the key is absent.
   Used by the compiler driver to append the host @INC dirs. */
const char *perl_config_lookup(const char *key);
int        perl_config_exists(PerlValue *keyPV);
PerlArray *perl_config_keys(void);
PerlValue *perl_config_myconfig(void);
PerlValue *perl_config_configsh(void);
PerlValue *perl_config_config_vars(PerlArray *args);
PerlValue *perl_config_config_re(PerlValue *patternPV);
int        perl_env_exists(PerlValue *keyPV);

#ifdef __cplusplus
}
#endif

#endif /* PERLC_RUNTIME_H */
