/* Native FindBin, Symbol, IPC::Open2/Open3, IO::Handle/File/Socket,
   Socket, MIME::Base64, Digest::MD5, Digest::SHA. */
#define _GNU_SOURCE
#include "runtime.h"
#include "html_entities.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <limits.h>
#include <libgen.h>
#include <sys/time.h>
#include <sys/select.h>
#include <ctype.h>
#include <math.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <dlfcn.h>

#define PV_FLAG_AUTOFLUSH (1u << 25)

PerlValue *perl_stdlib_method(PerlValue *obj, const char *method, PerlArray *args);

/* A list result owns its array (perl_array_to_list_return also frees it in
   scalar context): an object's internal array goes out as a copy. */
static PerlArray *nst_list_copy(PerlArray *src) {
    PerlArray *a = perl_array_new();
    for (long long i = 0; src && i < src->len; i++) perl_array_push(a, src->elems[i]);
    return a;
}

static FILE *nst_fp(PerlValue *pv) {
    if (!pv) return NULL;
    if (pv->tag == PERL_FILEHANDLE) return (FILE *)pv->pval;
    if (pv->tag == PERL_REF_SCALAR && pv->pval)
        return nst_fp((PerlValue *)pv->pval);
    return NULL;
}

static int nst_is_io_class(const char *c) {
    if (!c) return 0;
    return strcmp(c, "IO::Handle") == 0 || strcmp(c, "IO::File") == 0 ||
           strcmp(c, "IO::Socket") == 0 || strcmp(c, "IO::Socket::INET") == 0 ||
           strcmp(c, "IO::Socket::IP") == 0 || strcmp(c, "IO::Socket::UNIX") == 0 ||
           strcmp(c, "FileHandle") == 0 || strcmp(c, "IO::Seekable") == 0;
}

/* Host SSL availability: perlc's HTTP::Tiny is a stub (no IO::Socket::SSL),
   but `can_ssl` must still reflect whether the host can do SSL, matching real
   Perl's `HTTP::Tiny::can_ssl` (which returns 1 iff OpenSSL is usable). We
   probe the shared libssl lib via dlopen() (same machinery perlc uses for
   do/syscall/XS loading) so the binary stays standalone -- no perl fork.
   Returns 1 when libssl (or libcrypto) loads, 0 otherwise. */
static int nst_can_ssl(void) {
    /* Probe availability only; leave the lib mapped. (dlclose(NULL) faults
       on this glibc, so we never close.) */
    if (dlopen("libssl.so.3", RTLD_NOW | RTLD_LOCAL)) return 1;
    if (dlopen("libssl.so", RTLD_NOW | RTLD_LOCAL)) return 1;
    if (dlopen("libcrypto.so.3", RTLD_NOW | RTLD_LOCAL)) return 1;
    return 0;
}

static void nst_bless_fh(PerlValue *fh, const char *cls) {
    if (!fh) return;
    if (fh->blessed_class) free(fh->blessed_class);
    fh->blessed_class = strdup(cls);
}

static PerlValue *nst_new_fh(FILE *fp, const char *cls) {
    PerlValue *fh = perl_alloc_undef();
    fh->tag = PERL_FILEHANDLE;
    fh->pval = fp;
    if (cls) nst_bless_fh(fh, cls);
    return fh;
}

static const char *nst_fopen_mode(const char *m) {
    if (!m || !*m) return "r";
    if (m[0] == 'r' || m[0] == '<') {
        if (strchr(m, '+') || (m[0] == '+' && m[1] == '<')) return "r+";
        return "r";
    }
    if (m[0] == 'w' || m[0] == '>') {
        if (m[0] == '>' && m[1] == '>') return "a";
        if (strchr(m, '+')) return "w+";
        return "w";
    }
    if (m[0] == 'a') return strchr(m, '+') ? "a+" : "a";
    if (m[0] == '+') {
        if (m[1] == '<') return "r+";
        if (m[1] == '>') return "w+";
    }
    return "r";
}

/* ── FindBin ─────────────────────────────────────────────────────────────── */

static char s_fb_bin[PATH_MAX];
static char s_fb_script[PATH_MAX];
static char s_fb_realbin[PATH_MAX];
static char s_fb_realscript[PATH_MAX];
static int  s_fb_inited;

static void nst_set_pkg_str(const char *qual, const char *val) {
    /* Same glob registry D110's $FindBin::Bin read path uses. */
    PerlValue *cell = perl_glob_get_scalar(qual);
    PerlValue *sv = perl_alloc_string(val ? val : "");
    perl_assign(cell, sv);
    perl_free(sv);
}

void perl_findbin_init(const char *script_path) {
    char resolved[PATH_MAX];
    char copy[PATH_MAX];
    const char *path = script_path && script_path[0] ? script_path : "";
    const char *base;
    s_fb_inited = 1;
    if (!path[0]) path = ".";
    if (realpath(path, resolved)) {
        strncpy(s_fb_realscript, resolved, sizeof(s_fb_realscript) - 1);
        s_fb_realscript[sizeof(s_fb_realscript) - 1] = '\0';
    } else {
        strncpy(s_fb_realscript, path, sizeof(s_fb_realscript) - 1);
        s_fb_realscript[sizeof(s_fb_realscript) - 1] = '\0';
    }
    strncpy(copy, s_fb_realscript, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';
    {
        char *dir = dirname(copy);
        strncpy(s_fb_realbin, dir, sizeof(s_fb_realbin) - 1);
        s_fb_realbin[sizeof(s_fb_realbin) - 1] = '\0';
    }
    strncpy(s_fb_bin, s_fb_realbin, sizeof(s_fb_bin) - 1);
    base = strrchr(s_fb_realscript, '/');
    strncpy(s_fb_script, base ? base + 1 : s_fb_realscript, sizeof(s_fb_script) - 1);
    s_fb_script[sizeof(s_fb_script) - 1] = '\0';
    nst_set_pkg_str("FindBin::Bin", s_fb_bin);
    nst_set_pkg_str("FindBin::Dir", s_fb_bin);
    nst_set_pkg_str("FindBin::Script", s_fb_script);
    nst_set_pkg_str("FindBin::RealBin", s_fb_realbin);
    nst_set_pkg_str("FindBin::RealScript", s_fb_realscript);
}

PerlValue *perl_findbin_get(const char *which) {
    if (!s_fb_inited) perl_findbin_init("");
    if (!which) return perl_alloc_string("");
    if (strcmp(which, "Bin") == 0 || strcmp(which, "Dir") == 0)
        return perl_alloc_string(s_fb_bin);
    if (strcmp(which, "Script") == 0) return perl_alloc_string(s_fb_script);
    if (strcmp(which, "RealBin") == 0) return perl_alloc_string(s_fb_realbin);
    if (strcmp(which, "RealScript") == 0) return perl_alloc_string(s_fb_realscript);
    return perl_alloc_string("");
}

/* ── Symbol ──────────────────────────────────────────────────────────────── */

static int s_gensym_n;

PerlValue *perl_symbol_gensym(void) {
    char name[64];
    snprintf(name, sizeof name, "Symbol::GEN%04d", ++s_gensym_n);
    PerlValue *cell = perl_glob_get_scalar(name);
    cell->tag = PERL_FILEHANDLE;
    cell->pval = NULL;
    perl_glob_set_io(name, cell);
    return cell;
}

PerlValue *perl_symbol_qualify(PerlValue *name, PerlValue *pkg) {
    char *n = perl_to_string_dup(name);
    char *p = pkg ? perl_to_string_dup(pkg) : strdup("main");
    PerlValue *out;
    if (!n) n = strdup("");
    if (!p || !p[0]) { free(p); p = strdup("main"); }
    if (strstr(n, "::")) {
        out = perl_alloc_string(n);
    } else {
        char buf[1024];
        snprintf(buf, sizeof buf, "%s::%s", p, n);
        out = perl_alloc_string(buf);
    }
    free(n); free(p);
    return out;
}

/* ── IPC::Open2 / Open3 ──────────────────────────────────────────────────── */

static void nst_assign_fp(PerlValue *slot, FILE *fp) {
    if (!slot) { if (fp) fclose(fp); return; }
    if (slot->tag == PERL_FILEHANDLE && slot->pval && slot->pval != fp)
        fclose((FILE *)slot->pval);
    slot->tag = PERL_FILEHANDLE;
    slot->pval = fp;
    slot->matchpos = 0;
}

PerlValue *perl_open3(PerlValue *to_chld, PerlValue *from_chld, PerlValue *err_chld,
                      PerlArray *cmd, int with_err) {
    int pin[2] = {-1,-1}, pout[2] = {-1,-1}, perr[2] = {-1,-1};
    pid_t pid;
    int need_in = 1, need_out = 1, need_err = with_err;
    /* #11: a false CHLD_ERR ('' or undef) puts the child's stderr on its
       stdout (prove --merge) */
    int merge_err = with_err && err_chld && err_chld->tag != PERL_FILEHANDLE &&
                    !perl_is_true(err_chld);
    if (merge_err) need_err = 0;
    if (nst_fp(to_chld)) need_in = 0;
    if (nst_fp(from_chld)) need_out = 0;
    if (with_err && nst_fp(err_chld)) need_err = 0;
    if (need_in && pipe(pin) != 0) return perl_alloc_undef();
    if (need_out && pipe(pout) != 0) return perl_alloc_undef();
    if (need_err && pipe(perr) != 0) return perl_alloc_undef();
    pid = fork();
    if (pid < 0) return perl_alloc_undef();
    if (pid == 0) {
        if (need_in) {
            dup2(pin[0], STDIN_FILENO);
            close(pin[0]); close(pin[1]);
        }
        if (need_out) {
            dup2(pout[1], STDOUT_FILENO);
            close(pout[0]); close(pout[1]);
        }
        if (merge_err) {
            dup2(STDOUT_FILENO, STDERR_FILENO);
        } else if (need_err) {
            dup2(perr[1], STDERR_FILENO);
            close(perr[0]); close(perr[1]);
        } else if (with_err && nst_fp(err_chld)) {
            int fd = fileno(nst_fp(err_chld));
            if (fd >= 0) dup2(fd, STDERR_FILENO);
        }
        if (!cmd || cmd->len < 1) _exit(127);
        if (cmd->len == 1) {
            char *line = perl_to_string_dup(cmd->elems[0]);
            execl("/bin/sh", "sh", "-c", line ? line : "", (char *)NULL);
            _exit(127);
        } else {
            char **argv = calloc((size_t)cmd->len + 1, sizeof(char *));
            long long i;
            for (i = 0; i < cmd->len; i++)
                argv[i] = perl_to_string_dup(cmd->elems[i]);
            execvp(argv[0], argv);
            _exit(127);
        }
    }
    if (need_in) {
        close(pin[0]);
        nst_assign_fp(to_chld, fdopen(pin[1], "w"));
    }
    if (need_out) {
        close(pout[1]);
        nst_assign_fp(from_chld, fdopen(pout[0], "r"));
    }
    if (need_err) {
        close(perr[1]);
        nst_assign_fp(err_chld, fdopen(perr[0], "r"));
    }
    return perl_alloc_int((long long)pid);
}

/* ── MIME::Base64 ────────────────────────────────────────────────────────── */

static const char B64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static const char B64URL[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

static PerlValue *nst_b64_enc(const unsigned char *src, size_t n,
                              const char *tbl, int pad, const char *eol, int wrap) {
    size_t outn = ((n + 2) / 3) * 4;
    size_t extra = 0, col = 0, o = 0;
    char *out;
    size_t i;
    size_t eollen = eol ? strlen(eol) : 0;
    if (wrap && eollen) extra = (outn / 76) * eollen + eollen;
    out = malloc(outn + extra + 1);
    for (i = 0; i < n; i += 3) {
        unsigned int v = (unsigned int)src[i] << 16;
        if (i + 1 < n) v |= (unsigned int)src[i + 1] << 8;
        if (i + 2 < n) v |= (unsigned int)src[i + 2];
        out[o++] = tbl[(v >> 18) & 63];
        out[o++] = tbl[(v >> 12) & 63];
        if (i + 1 < n) out[o++] = tbl[(v >> 6) & 63];
        else if (pad) out[o++] = '=';
        if (i + 2 < n) out[o++] = tbl[v & 63];
        else if (pad) out[o++] = '=';
        col += 4;
        if (wrap && eollen && col >= 76) {
            memcpy(out + o, eol, eollen); o += eollen; col = 0;
        }
    }
    if (wrap && eollen && o > 0 && (o < eollen || memcmp(out + o - eollen, eol, eollen) != 0)) {
        memcpy(out + o, eol, eollen); o += eollen;
    }
    out[o] = '\0';
    {
        PerlValue *pv = perl_alloc_string_len(out, (long long)o);
        free(out);
        return pv;
    }
}

static int nst_b64_val(int c, int url) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (!url && c == '+') return 62;
    if (!url && c == '/') return 63;
    if (url && c == '-') return 62;
    if (url && c == '_') return 63;
    return -1;
}

static PerlValue *nst_b64_dec(const char *s, long long slen, int url) {
    unsigned char *out = malloc((size_t)slen + 4);
    size_t o = 0;
    int acc = 0, nbits = 0;
    long long i;
    for (i = 0; i < slen; i++) {
        int v = nst_b64_val((unsigned char)s[i], url);
        if (v < 0) continue;
        acc = (acc << 6) | v;
        nbits += 6;
        if (nbits >= 8) {
            nbits -= 8;
            out[o++] = (unsigned char)((acc >> nbits) & 0xff);
        }
    }
    {
        PerlValue *pv = perl_alloc_string_len((char *)out, (long long)o);
        free(out);
        return pv;
    }
}

PerlValue *perl_b64_encode(PerlValue *data, PerlValue *eol) {
    long long n = 0;
    char *s = perl_to_string_dup_len(data, &n);
    const char *e = "\n";
    int wrap = 1;
    PerlValue *r;
    if (eol) {
        if (eol->tag == PERL_UNDEF) { e = "\n"; wrap = 1; }
        else {
            e = perl_to_string(eol);
            wrap = e && e[0];
        }
    }
    r = nst_b64_enc((unsigned char *)(s ? s : ""), (size_t)n, B64, 1, e, wrap);
    free(s);
    return r;
}

PerlValue *perl_b64_decode(PerlValue *data) {
    long long n = 0;
    char *s = perl_to_string_dup_len(data, &n);
    PerlValue *r = nst_b64_dec(s ? s : "", n, 0);
    free(s);
    return r;
}

PerlValue *perl_b64_encode_url(PerlValue *data) {
    long long n = 0;
    char *s = perl_to_string_dup_len(data, &n);
    PerlValue *r = nst_b64_enc((unsigned char *)(s ? s : ""), (size_t)n, B64URL, 0, "", 0);
    free(s);
    return r;
}

PerlValue *perl_b64_decode_url(PerlValue *data) {
    long long n = 0;
    char *s = perl_to_string_dup_len(data, &n);
    PerlValue *r = nst_b64_dec(s ? s : "", n, 1);
    free(s);
    return r;
}

/* ── Digest ──────────────────────────────────────────────────────────────── */

typedef struct {
    const EVP_MD *md;
    EVP_MD_CTX *ctx;
    int refcount;
} PerlDigest;

static PerlValue *nst_digest_new(const EVP_MD *md, const char *cls) {
    PerlDigest *d = calloc(1, sizeof *d);
    PerlValue *pv;
    d->md = md;
    d->refcount = 1;
    d->ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(d->ctx, md, NULL);
    pv = perl_alloc_xs_ptr(d);
    pv->blessed_class = strdup(cls);
    return pv;
}

static PerlDigest *nst_digest(PerlValue *obj) {
    if (!obj || obj->tag != PERL_XS_PTR || !obj->pval) return NULL;
    if (!obj->blessed_class) return NULL;
    if (strncmp(obj->blessed_class, "Digest::", 8) != 0) return NULL;
    return (PerlDigest *)obj->pval;
}

void perl_digest_retain(PerlValue *v) {
    PerlDigest *d = nst_digest(v);
    if (d) d->refcount++;
}

void perl_digest_free_pv(PerlValue *v) {
    PerlDigest *d = nst_digest(v);
    if (!d) return;
    v->pval = NULL;
    if (--d->refcount > 0) return;
    if (d->ctx) EVP_MD_CTX_free(d->ctx);
    free(d);
}

static PerlValue *nst_digest_bytes(const EVP_MD *md, PerlArray *args) {
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    unsigned char out[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    long long i;
    EVP_DigestInit_ex(ctx, md, NULL);
    for (i = 0; args && i < args->len; i++) {
        long long ln = 0;
        char *s = perl_to_string_dup_len(args->elems[i], &ln);
        if (s && ln) EVP_DigestUpdate(ctx, s, (size_t)ln);
        free(s);
    }
    EVP_DigestFinal_ex(ctx, out, &n);
    EVP_MD_CTX_free(ctx);
    return perl_alloc_string_len((char *)out, (long long)n);
}

static PerlValue *nst_hex(PerlValue *raw) {
    long long n = 0;
    char *s = perl_to_string_dup_len(raw, &n);
    char *hex = malloc((size_t)n * 2 + 1);
    long long i;
    for (i = 0; i < n; i++)
        sprintf(hex + i * 2, "%02x", (unsigned char)s[i]);
    hex[n * 2] = '\0';
    {
        PerlValue *pv = perl_alloc_string_len(hex, n * 2);
        free(hex); free(s); perl_free(raw);
        return pv;
    }
}

 /* HMAC(DATA, KEY) via the host EVP. Digest::SHA's hmac_sha*_hex/base64 take
    the data first and the key second; the caller splits @_ accordingly. */
 static PerlValue *nst_hmac(const EVP_MD *md, PerlValue *key, PerlValue *data) {
     long long kl = 0, dl = 0;
     char *ks = perl_to_string_dup_len(key, &kl);
     char *ds = perl_to_string_dup_len(data, &dl);
     unsigned char out[EVP_MAX_MD_SIZE];
     unsigned int n = 0;
     unsigned char *rk = (unsigned char *)(ks ? ks : "");
     unsigned char *dd = (unsigned char *)(ds ? ds : "");
     HMAC(md, rk, (int)kl, dd, (size_t)dl, out, &n);
     free(ks); free(ds);
     return perl_alloc_string_len((char *)out, (long long)n);
 }

static PerlValue *nst_b64_nopad(PerlValue *raw) {
    long long n = 0;
    char *s = perl_to_string_dup_len(raw, &n);
    PerlValue *enc = nst_b64_enc((unsigned char *)(s ? s : ""), (size_t)n, B64, 0, "", 0);
    free(s); perl_free(raw);
    return enc;
}

static const EVP_MD *nst_md_by_name(const char *n) {
    if (!n) return EVP_sha256();
    if (strcmp(n, "MD5") == 0 || strcmp(n, "md5") == 0) return EVP_md5();
    if (strcmp(n, "SHA1") == 0 || strcmp(n, "SHA-1") == 0 || strcmp(n, "1") == 0)
        return EVP_sha1();
    if (strcmp(n, "SHA224") == 0 || strcmp(n, "SHA-224") == 0 || strcmp(n, "224") == 0)
        return EVP_sha224();
    if (strcmp(n, "SHA256") == 0 || strcmp(n, "SHA-256") == 0 || strcmp(n, "256") == 0)
        return EVP_sha256();
    if (strcmp(n, "SHA384") == 0 || strcmp(n, "SHA-384") == 0 || strcmp(n, "384") == 0)
        return EVP_sha384();
    if (strcmp(n, "SHA512") == 0 || strcmp(n, "SHA-512") == 0 || strcmp(n, "512") == 0)
        return EVP_sha512();
    return EVP_sha256();
}

PerlValue *perl_digest_call(const char *name, PerlArray *args) {
    const char *n = name ? name : "";
    const char *bare = strrchr(n, ':');
    if (bare) bare++; else bare = n;
    if (strcmp(bare, "md5") == 0) return nst_digest_bytes(EVP_md5(), args);
    if (strcmp(bare, "md5_hex") == 0) return nst_hex(nst_digest_bytes(EVP_md5(), args));
    if (strcmp(bare, "md5_base64") == 0) return nst_b64_nopad(nst_digest_bytes(EVP_md5(), args));
    if (strcmp(bare, "sha1") == 0) return nst_digest_bytes(EVP_sha1(), args);
    if (strcmp(bare, "sha1_hex") == 0) return nst_hex(nst_digest_bytes(EVP_sha1(), args));
    if (strcmp(bare, "sha1_base64") == 0) return nst_b64_nopad(nst_digest_bytes(EVP_sha1(), args));
    if (strcmp(bare, "sha256") == 0) return nst_digest_bytes(EVP_sha256(), args);
    if (strcmp(bare, "sha256_hex") == 0) return nst_hex(nst_digest_bytes(EVP_sha256(), args));
    if (strcmp(bare, "sha256_base64") == 0) return nst_b64_nopad(nst_digest_bytes(EVP_sha256(), args));
    if (strcmp(bare, "sha384") == 0) return nst_digest_bytes(EVP_sha384(), args);
    if (strcmp(bare, "sha384_hex") == 0) return nst_hex(nst_digest_bytes(EVP_sha384(), args));
    if (strcmp(bare, "sha512") == 0) return nst_digest_bytes(EVP_sha512(), args);
    if (strcmp(bare, "sha512_hex") == 0) return nst_hex(nst_digest_bytes(EVP_sha512(), args));
    if (strcmp(bare, "sha512_base64") == 0) return nst_b64_nopad(nst_digest_bytes(EVP_sha512(), args));
    if (strcmp(bare, "hmac_sha1_hex") == 0) return nst_hex(nst_hmac(EVP_sha1(), args && args->len > 1 ? args->elems[1] : perl_alloc_undef(), args && args->len > 0 ? args->elems[0] : perl_alloc_undef()));
    if (strcmp(bare, "hmac_sha1_base64") == 0) return nst_b64_nopad(nst_hmac(EVP_sha1(), args && args->len > 1 ? args->elems[1] : perl_alloc_undef(), args && args->len > 0 ? args->elems[0] : perl_alloc_undef()));
    if (strcmp(bare, "hmac_sha256_hex") == 0) return nst_hex(nst_hmac(EVP_sha256(), args && args->len > 1 ? args->elems[1] : perl_alloc_undef(), args && args->len > 0 ? args->elems[0] : perl_alloc_undef()));
    if (strcmp(bare, "hmac_sha256_base64") == 0) return nst_b64_nopad(nst_hmac(EVP_sha256(), args && args->len > 1 ? args->elems[1] : perl_alloc_undef(), args && args->len > 0 ? args->elems[0] : perl_alloc_undef()));
    return perl_alloc_undef();
}

PerlValue *perl_digest_method(PerlValue *obj, const char *method, PerlArray *args) {
    PerlDigest *d;
    if (obj && obj->tag == PERL_STRING && obj->sval) {
        if (strcmp(method, "new") == 0) {
            if (strcmp(obj->sval, "Digest::MD5") == 0)
                return nst_digest_new(EVP_md5(), "Digest::MD5");
            if (strcmp(obj->sval, "Digest::SHA") == 0) {
                const char *alg = "256";
                if (args && args->len > 0) alg = perl_to_string(args->elems[0]);
                return nst_digest_new(nst_md_by_name(alg), "Digest::SHA");
            }
            if (strcmp(obj->sval, "Digest") == 0) {
                const char *alg = args && args->len ? perl_to_string(args->elems[0]) : "SHA-256";
                if (strcmp(alg, "MD5") == 0 || strcmp(alg, "md5") == 0)
                    return nst_digest_new(EVP_md5(), "Digest::MD5");
                return nst_digest_new(nst_md_by_name(alg), "Digest::SHA");
            }
        }
    }
    d = nst_digest(obj);
    if (!d) return NULL;
    if (strcmp(method, "add") == 0) {
        long long i;
        for (i = 0; args && i < args->len; i++) {
            long long ln = 0;
            char *s = perl_to_string_dup_len(args->elems[i], &ln);
            if (s && ln) EVP_DigestUpdate(d->ctx, s, (size_t)ln);
            free(s);
        }
        return perl_clone(obj);
    }
    if (strcmp(method, "addfile") == 0) {
        FILE *fp = args && args->len ? nst_fp(args->elems[0]) : NULL;
        char buf[4096];
        size_t n;
        int close_fp = 0;
        if (!fp && args && args->len) {
            char *path = perl_to_string_dup(args->elems[0]);
            /* Perl: addfile('-') reads STDIN (not a file named '-'). Read
               the live stdin stream directly; do not close it (close_fp
               stays 0) to match perl, which leaves STDIN open. */
            if (path && strcmp(path, "-") == 0) {
                fp = stdin;
            } else {
                fp = fopen(path ? path : "", "rb");
                close_fp = 1;
            }
            free(path);
        }
        if (!fp) return perl_clone(obj);
        while ((n = fread(buf, 1, sizeof buf, fp)) > 0)
            EVP_DigestUpdate(d->ctx, buf, n);
        if (close_fp) fclose(fp);
        return perl_clone(obj);
    }
    if (strcmp(method, "digest") == 0 || strcmp(method, "hexdigest") == 0 ||
        strcmp(method, "b64digest") == 0) {
        unsigned char out[EVP_MAX_MD_SIZE];
        unsigned int n = 0;
        PerlValue *raw;
        EVP_DigestFinal_ex(d->ctx, out, &n);
        EVP_DigestInit_ex(d->ctx, d->md, NULL);
        raw = perl_alloc_string_len((char *)out, (long long)n);
        if (strcmp(method, "hexdigest") == 0) return nst_hex(raw);
        if (strcmp(method, "b64digest") == 0) return nst_b64_nopad(raw);
        return raw;
    }
    if (strcmp(method, "reset") == 0 || strcmp(method, "new") == 0) {
        EVP_DigestInit_ex(d->ctx, d->md, NULL);
        return perl_clone(obj);
    }
    if (strcmp(method, "clone") == 0) {
        PerlDigest *c = calloc(1, sizeof *c);
        PerlValue *pv;
        c->md = d->md;
        c->refcount = 1;
        c->ctx = EVP_MD_CTX_new();
        EVP_MD_CTX_copy_ex(c->ctx, d->ctx);
        pv = perl_alloc_xs_ptr(c);
        pv->blessed_class = strdup(obj->blessed_class);
        return pv;
    }
    if (strcmp(method, "DESTROY") == 0) {
        perl_digest_free_pv(obj);
        return perl_alloc_undef();
    }
    return perl_alloc_undef();
}

/* ── Sub::Util ──────────────────────────────────────────────────────────── */

/* Sub::Util::set_subname(NAME, CODE): perl's set_subname stamps the given
   debug name onto CODE and then returns CODE unchanged. perlc never observes
   the debug name here, so this is the passthrough the mojolicious
   Mojo::BaseUtil::monkey_patch idiom (*{...} = set_subname(...)) relies on:
   ignore NAME and hand CODE back exactly as given (identity preserved — the
   same PerlValue*, never cloned). */
PerlValue *perl_set_subname(PerlValue *name, PerlValue *code) {
    (void)name;
    return code;
}

/* ── Socket ──────────────────────────────────────────────────────────────── */

PerlValue *perl_socket_const(const char *name) {
    const char *n = name ? name : "";
    const char *bare = strrchr(n, ':');
    if (bare && bare[1]) n = bare + 1;
#define C(sym) do { if (strcmp(n, #sym) == 0) return perl_alloc_int((long long)sym); } while (0)
    C(AF_INET); C(AF_INET6); C(AF_UNIX); C(AF_UNSPEC);
    C(PF_INET); C(PF_INET6); C(PF_UNIX);
    C(SOCK_STREAM); C(SOCK_DGRAM); C(SOCK_RAW);
#ifdef SOCK_SEQPACKET
    C(SOCK_SEQPACKET);
#endif
    C(SOL_SOCKET); C(SO_REUSEADDR); C(SO_KEEPALIVE); C(SO_LINGER);
    C(SO_BROADCAST); C(SO_OOBINLINE); C(SO_SNDBUF); C(SO_RCVBUF);
    C(SO_ERROR); C(SO_TYPE);
#ifdef SO_REUSEPORT
    C(SO_REUSEPORT);
#endif
    C(SHUT_RD); C(SHUT_WR); C(SHUT_RDWR);
    C(SOMAXCONN);
#ifdef MSG_NOSIGNAL
    C(MSG_NOSIGNAL);
#endif
    C(MSG_OOB); C(MSG_PEEK); C(MSG_DONTROUTE);
    C(IPPROTO_TCP); C(IPPROTO_UDP); C(IPPROTO_IP);
#undef C
    if (strcmp(n, "INADDR_ANY") == 0)
        return perl_alloc_string_len("\0\0\0\0", 4);
    if (strcmp(n, "INADDR_BROADCAST") == 0)
        return perl_alloc_string_len("\xff\xff\xff\xff", 4);
    if (strcmp(n, "INADDR_LOOPBACK") == 0)
        return perl_alloc_string_len("\x7f\0\0\x01", 4);
    if (strcmp(n, "INADDR_NONE") == 0)
        return perl_alloc_string_len("\xff\xff\xff\xff", 4);
    return perl_alloc_undef();
}

static PerlValue *nst_pack4(const void *p) {
    return perl_alloc_string_len((const char *)p, 4);
}

PerlValue *perl_socket_call(const char *name, PerlArray *args) {
    const char *n = name ? name : "";
    const char *bare = strrchr(n, ':');
    if (bare && bare[1]) n = bare + 1;
    if (strcmp(n, "inet_aton") == 0) {
        char *s = args && args->len ? perl_to_string_dup(args->elems[0]) : strdup("");
        struct in_addr a;
        PerlValue *r;
        if (inet_aton(s ? s : "", &a))
            r = nst_pack4(&a);
        else {
            struct hostent *he = gethostbyname(s ? s : "");
            if (he && he->h_addr_list && he->h_addr_list[0])
                r = nst_pack4(he->h_addr_list[0]);
            else
                r = perl_alloc_undef();
        }
        free(s);
        return r;
    }
    if (strcmp(n, "inet_ntoa") == 0) {
        long long ln = 0;
        char *s = args && args->len ? perl_to_string_dup_len(args->elems[0], &ln) : NULL;
        struct in_addr a;
        PerlValue *r;
        memset(&a, 0, sizeof a);
        if (s && ln >= 4) memcpy(&a, s, 4);
        r = perl_alloc_string(inet_ntoa(a));
        free(s);
        return r;
    }
    if (strcmp(n, "pack_sockaddr_in") == 0 ||
        (strcmp(n, "sockaddr_in") == 0 && args && args->len >= 2)) {
        long long port = args && args->len ? perl_to_int(args->elems[0]) : 0;
        long long ln = 0;
        char *addr = args && args->len > 1 ? perl_to_string_dup_len(args->elems[1], &ln) : NULL;
        struct sockaddr_in sin;
        memset(&sin, 0, sizeof sin);
        sin.sin_family = AF_INET;
        sin.sin_port = htons((uint16_t)port);
        if (addr && ln >= 4) memcpy(&sin.sin_addr, addr, 4);
        free(addr);
        return perl_alloc_string_len((char *)&sin, sizeof sin);
    }
    if (strcmp(n, "sockaddr_in") == 0) {
        /* 1-arg form unpacks; scalar context yields the address (last). */
        PerlArray *av = perl_socket_unpack_in(args && args->len ? args->elems[0] : NULL);
        PerlValue *r = perl_array_get(av, 1);
        perl_array_free(av);
        return r;
    }
    if (strcmp(n, "sockaddr_family") == 0) {
        long long ln = 0;
        char *s = args && args->len ? perl_to_string_dup_len(args->elems[0], &ln) : NULL;
        int fam = 0;
        if (s && ln >= (long long)sizeof(sa_family_t))
            memcpy(&fam, s, sizeof(sa_family_t));
        free(s);
        return perl_alloc_int(fam);
    }
    if (strcmp(n, "pack_sockaddr_un") == 0 ||
        (strcmp(n, "sockaddr_un") == 0 && args && args->len != 1)) {
        char *path = args && args->len ? perl_to_string_dup(args->elems[0]) : strdup("");
        struct sockaddr_un un;
        memset(&un, 0, sizeof un);
        un.sun_family = AF_UNIX;
        strncpy(un.sun_path, path ? path : "", sizeof(un.sun_path) - 1);
        free(path);
        return perl_alloc_string_len((char *)&un, sizeof un);
    }
    if (strcmp(n, "sockaddr_un") == 0) {
        PerlArray *av = perl_socket_unpack_un(args && args->len ? args->elems[0] : NULL);
        PerlValue *r = perl_array_get(av, 0);
        perl_array_free(av);
        return r;
    }
    if (strcmp(n, "inet_pton") == 0) {
        int af = args && args->len ? (int)perl_to_int(args->elems[0]) : AF_INET;
        char *s = args && args->len > 1 ? perl_to_string_dup(args->elems[1]) : strdup("");
        unsigned char buf[16];
        PerlValue *r;
        if (inet_pton(af, s ? s : "", buf) == 1)
            r = perl_alloc_string_len((char *)buf, af == AF_INET6 ? 16 : 4);
        else
            r = perl_alloc_undef();
        free(s);
        return r;
    }
    if (strcmp(n, "inet_ntop") == 0) {
        int af = args && args->len ? (int)perl_to_int(args->elems[0]) : AF_INET;
        long long ln = 0;
        char *s = args && args->len > 1 ? perl_to_string_dup_len(args->elems[1], &ln) : NULL;
        char out[INET6_ADDRSTRLEN];
        PerlValue *r;
        if (s && inet_ntop(af, s, out, sizeof out))
            r = perl_alloc_string(out);
        else
            r = perl_alloc_undef();
        free(s);
        return r;
    }
    return perl_socket_const(n);
}

PerlArray *perl_socket_unpack_in(PerlValue *sa) {
    long long ln = 0;
    char *s = perl_to_string_dup_len(sa, &ln);
    struct sockaddr_in sin;
    PerlArray *av = perl_array_new();
    memset(&sin, 0, sizeof sin);
    if (s && ln >= (long long)sizeof(sin.sin_family) + 2 + 4)
        memcpy(&sin, s, (size_t)(ln < (long long)sizeof sin ? ln : (long long)sizeof sin));
    perl_array_push_nc(av, perl_alloc_int(ntohs(sin.sin_port)));
    perl_array_push(av, nst_pack4(&sin.sin_addr));
    free(s);
    return av;
}

PerlArray *perl_socket_unpack_un(PerlValue *sa) {
    long long ln = 0;
    char *s = perl_to_string_dup_len(sa, &ln);
    struct sockaddr_un un;
    PerlArray *av = perl_array_new();
    memset(&un, 0, sizeof un);
    if (s && ln > 0)
        memcpy(&un, s, (size_t)(ln < (long long)sizeof un ? ln : (long long)sizeof un));
    perl_array_push_nc(av, perl_alloc_string(un.sun_path));
    free(s);
    return av;
}

/* ── IO::Socket::INET / IP ───────────────────────────────────────────────── */

static PerlValue *nst_opt(PerlArray *args, const char *key) {
    long long i;
    if (!args) return NULL;
    for (i = 0; i + 1 < args->len; i += 2) {
        char *k = perl_to_string_dup(args->elems[i]);
        int hit = k && strcasecmp(k, key) == 0;
        free(k);
        if (hit) return args->elems[i + 1];
    }
    return NULL;
}

static int nst_truth(PerlValue *pv) {
    if (!pv || pv->tag == PERL_UNDEF) return 0;
    if (pv->tag == PERL_INT) return pv->ival != 0;
    if (pv->tag == PERL_STRING) return pv->slen > 0;
    return 1;
}

static void nst_parse_hostport(const char *s, char *host, size_t hostn, int *port) {
    const char *colon;
    host[0] = '\0';
    if (!s) return;
    colon = strrchr(s, ':');
    if (colon && colon != s) {
        size_t n = (size_t)(colon - s);
        if (n >= hostn) n = hostn - 1;
        memcpy(host, s, n); host[n] = '\0';
        *port = atoi(colon + 1);
    } else {
        strncpy(host, s, hostn - 1);
        host[hostn - 1] = '\0';
    }
}

static PerlValue *nst_sock_new(PerlArray *args, const char *cls) {
    PerlValue *peer = nst_opt(args, "PeerAddr");
    if (!peer) peer = nst_opt(args, "PeerHost");
    PerlValue *pport = nst_opt(args, "PeerPort");
    PerlValue *local = nst_opt(args, "LocalAddr");
    if (!local) local = nst_opt(args, "LocalHost");
    PerlValue *lport = nst_opt(args, "LocalPort");
    PerlValue *listen_pv = nst_opt(args, "Listen");
    PerlValue *reuse = nst_opt(args, "Reuse");
    if (!reuse) reuse = nst_opt(args, "ReuseAddr");
    PerlValue *proto = nst_opt(args, "Proto");
    int socktype = SOCK_STREAM;
    int fd, on = 1;
    struct sockaddr_in sin;
    char host[256] = "";
    int port = 0;
    FILE *fp;
    PerlValue *fh;
    if (proto) {
        char *ps = perl_to_string_dup(proto);
        if (ps && (strcmp(ps, "udp") == 0 || strcmp(ps, "UDP") == 0))
            socktype = SOCK_DGRAM;
        free(ps);
    }
    if (peer) {
        char *ps = perl_to_string_dup(peer);
        nst_parse_hostport(ps, host, sizeof host, &port);
        free(ps);
    }
    if (pport) {
        char *ps = perl_to_string_dup(pport);
        if (ps && ps[0]) port = atoi(ps);
        free(ps);
    }
    fd = socket(AF_INET, socktype, 0);
    if (fd < 0) return perl_alloc_undef();
    if (nst_truth(reuse))
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    if (local || lport || listen_pv) {
        if (local) {
            char *ls = perl_to_string_dup(local);
            inet_aton(ls && ls[0] ? ls : "0.0.0.0", &sin.sin_addr);
            free(ls);
        } else {
            sin.sin_addr.s_addr = htonl(INADDR_ANY);
        }
        if (lport) sin.sin_port = htons((uint16_t)perl_to_int(lport));
        if (bind(fd, (struct sockaddr *)&sin, sizeof sin) != 0) {
            close(fd); return perl_alloc_undef();
        }
    }
    if (listen_pv) {
        int bl = (int)perl_to_int(listen_pv);
        if (bl <= 0) bl = SOMAXCONN;
        if (listen(fd, bl) != 0) { close(fd); return perl_alloc_undef(); }
    }
    if (host[0] && port > 0 && socktype == SOCK_STREAM) {
        struct in_addr a;
        memset(&sin, 0, sizeof sin);
        sin.sin_family = AF_INET;
        sin.sin_port = htons((uint16_t)port);
        if (!inet_aton(host, &a)) {
            struct hostent *he = gethostbyname(host);
            if (!he || !he->h_addr_list[0]) { close(fd); return perl_alloc_undef(); }
            memcpy(&a, he->h_addr_list[0], 4);
        }
        sin.sin_addr = a;
        if (connect(fd, (struct sockaddr *)&sin, sizeof sin) != 0) {
            close(fd); return perl_alloc_undef();
        }
    }
    fp = fdopen(fd, "r+");
    if (!fp) { close(fd); return perl_alloc_undef(); }
    setvbuf(fp, NULL, _IONBF, 0);
    fh = nst_new_fh(fp, cls);
    fh->flags |= PV_FLAG_AUTOFLUSH;
    return fh;
}

static PerlValue *nst_unix_new(PerlArray *args) {
    PerlValue *local = nst_opt(args, "Local");
    PerlValue *peer = nst_opt(args, "Peer");
    PerlValue *listen_pv = nst_opt(args, "Listen");
    int fd, type = SOCK_STREAM;
    struct sockaddr_un un;
    FILE *fp;
    PerlValue *fh;
    PerlValue *tp = nst_opt(args, "Type");
    if (tp) type = (int)perl_to_int(tp);
    fd = socket(AF_UNIX, type, 0);
    if (fd < 0) return perl_alloc_undef();
    memset(&un, 0, sizeof un);
    un.sun_family = AF_UNIX;
    if (local) {
        char *p = perl_to_string_dup(local);
        strncpy(un.sun_path, p ? p : "", sizeof(un.sun_path) - 1);
        free(p);
        unlink(un.sun_path);
        if (bind(fd, (struct sockaddr *)&un, sizeof un) != 0) { close(fd); return perl_alloc_undef(); }
        if (listen_pv) {
            int bl = (int)perl_to_int(listen_pv);
            if (bl <= 0) bl = SOMAXCONN;
            if (listen(fd, bl) != 0) { close(fd); return perl_alloc_undef(); }
        }
    }
    if (peer) {
        char *p = perl_to_string_dup(peer);
        memset(&un, 0, sizeof un);
        un.sun_family = AF_UNIX;
        strncpy(un.sun_path, p ? p : "", sizeof(un.sun_path) - 1);
        free(p);
        if (connect(fd, (struct sockaddr *)&un, sizeof un) != 0) { close(fd); return perl_alloc_undef(); }
    }
    fp = fdopen(fd, "r+");
    if (!fp) { close(fd); return perl_alloc_undef(); }
    setvbuf(fp, NULL, _IONBF, 0);
    fh = nst_new_fh(fp, "IO::Socket::UNIX");
    fh->flags |= PV_FLAG_AUTOFLUSH;
    return fh;
}

static PerlValue *nst_pipe_new(void) {
    int fds[2];
    PerlHash *h;
    PerlValue *obj, *r, *w;
    FILE *rf, *wf;
    if (pipe(fds) != 0) return perl_alloc_undef();
    rf = fdopen(fds[0], "r");
    wf = fdopen(fds[1], "w");
    if (!rf || !wf) return perl_alloc_undef();
    r = nst_new_fh(rf, "IO::Handle");
    w = nst_new_fh(wf, "IO::Handle");
    h = perl_anon_hash_new();
    perl_hash_set_str(h, "r", r); perl_hash_set_str(h, "w", w);
    perl_free(r); perl_free(w);
    obj = perl_ref_hash(h);
    if (obj->blessed_class) free(obj->blessed_class);
    obj->blessed_class = strdup("IO::Pipe");
    return obj;
}

static PerlValue *nst_sockname(PerlValue *obj, int peer, int want_port) {
    FILE *fp = nst_fp(obj);
    struct sockaddr_in sin;
    socklen_t sl = sizeof sin;
    int fd;
    if (!fp) return perl_alloc_undef();
    fd = fileno(fp);
    memset(&sin, 0, sizeof sin);
    if (peer) {
        if (getpeername(fd, (struct sockaddr *)&sin, &sl) != 0)
            return perl_alloc_undef();
    } else {
        if (getsockname(fd, (struct sockaddr *)&sin, &sl) != 0)
            return perl_alloc_undef();
    }
    if (want_port) return perl_alloc_int(ntohs(sin.sin_port));
    return perl_alloc_string(inet_ntoa(sin.sin_addr));
}

/* ── IO::Handle / IO::File ───────────────────────────────────────────────── */

static PerlValue *nst_io_open(PerlArray *args, const char *cls) {
    char *path = NULL, *mode = NULL;
    FILE *fp;
    PerlValue *fh;
    if (args && args->len >= 1) path = perl_to_string_dup(args->elems[0]);
    if (args && args->len >= 2) mode = perl_to_string_dup(args->elems[1]);
    if (!path) { free(mode); return perl_alloc_undef(); }
    /* Single-arg IO::File->new("<$file"): a leading magic mode prefix
       ("<", ">", ">>", "+", "+<", "+>") is folded into the path.  Perl only
       recognises those as mode indicators (a leading letter such as "a" or
       "w" stays part of the filename), so peel just '<','>','+'.  mode is a
       read-only literal consumed immediately by fopen via nst_fopen_mode. */
    if (!mode && path[0] == '<') {
        mode = strdup("<");
        memmove(path, path + 1, strlen(path + 1) + 1);
    } else if (!mode && path[0] == '>') {
        mode = strdup(">");
        memmove(path, path + 1, strlen(path + 1) + 1);
    } else if (!mode && path[0] == '+' && (path[1] == '<' || path[1] == '>')) {
        mode = strdup(path[1] == '<' ? "+<" : "+>");
        memmove(path, path + 2, strlen(path + 2) + 1);
    }
    fp = fopen(path, nst_fopen_mode(mode));
    free(path); free(mode);
    if (!fp) return perl_alloc_undef();
    fh = nst_new_fh(fp, cls ? cls : "IO::File");
    return fh;
}

PerlValue *perl_io_method(PerlValue *obj, const char *method, PerlArray *args) {
    const char *cls = NULL;
    FILE *fp;
    if (!method) return NULL;
    if (obj && obj->tag == PERL_STRING && obj->sval)
        cls = obj->sval;
    else if (obj && obj->blessed_class)
        cls = obj->blessed_class;
    /* Do not steal Text::CSV->print / getline etc. */
    if (!nst_is_io_class(cls) && !(obj && obj->tag == PERL_FILEHANDLE))
        return NULL;

    if (cls && nst_is_io_class(cls) && strcmp(method, "new") == 0) {
        if (strcmp(cls, "IO::Socket::INET") == 0 || strcmp(cls, "IO::Socket::IP") == 0 ||
            strcmp(cls, "IO::Socket") == 0)
            return nst_sock_new(args, cls[11] ? cls : "IO::Socket::INET");
        if (strcmp(cls, "IO::Socket::UNIX") == 0)
            return nst_unix_new(args);
        if (strcmp(cls, "IO::File") == 0 || strcmp(cls, "IO::Handle") == 0 ||
            strcmp(cls, "FileHandle") == 0) {
            if (args && args->len >= 1)
                return nst_io_open(args, strcmp(cls, "FileHandle") == 0 ? "FileHandle" : "IO::File");
            return nst_new_fh(NULL, strcmp(cls, "FileHandle") == 0 ? "FileHandle" : "IO::File");
        }
        /* IO::Pipe is a hash object; handled in perl_wave45_method */
    }
    if (cls && strcmp(cls, "IO::File") == 0 && strcmp(method, "new_tmpfile") == 0) {
        FILE *t = tmpfile();
        if (!t) return perl_alloc_undef();
        return nst_new_fh(t, "IO::File");
    }

    fp = nst_fp(obj);

    if (strcmp(method, "open") == 0) {
        PerlValue *opened = nst_io_open(args, cls && nst_is_io_class(cls) ? cls : "IO::File");
        if (opened->tag == PERL_FILEHANDLE && obj) {
            if (obj->tag == PERL_FILEHANDLE && obj->pval && obj->pval != opened->pval)
                fclose((FILE *)obj->pval);
            obj->tag = PERL_FILEHANDLE;
            obj->pval = opened->pval;
            nst_bless_fh(obj, "IO::File");
            opened->pval = NULL;
            perl_free(opened);
            return perl_alloc_int(1);
        }
        perl_free(opened);
        return perl_alloc_undef();
    }
    if (strcmp(method, "fdopen") == 0) {
        int fd = args && args->len ? (int)perl_to_int(args->elems[0]) : -1;
        char *mode = args && args->len > 1 ? perl_to_string_dup(args->elems[1]) : strdup("r");
        FILE *nfp;
        if (fd < 0) { free(mode); return perl_alloc_undef(); }
        nfp = fdopen(fd, nst_fopen_mode(mode));
        free(mode);
        if (!nfp) return perl_alloc_undef();
        if (obj) {
            obj->tag = PERL_FILEHANDLE;
            obj->pval = nfp;
            nst_bless_fh(obj, cls && nst_is_io_class(cls) ? cls : "IO::Handle");
        }
        return perl_alloc_int(1);
    }
    if (strcmp(method, "getline") == 0) return perl_readline(obj);
    if (strcmp(method, "getlines") == 0) {
        PerlArray *av = perl_readline_all(obj);
        return perl_array_to_list_return(av);
    }
    if (strcmp(method, "autoflush") == 0) {
        long long old = obj && (obj->flags & PV_FLAG_AUTOFLUSH) ? 1 : 0;
        if (args && args->len) {
            if (nst_truth(args->elems[0])) {
                if (obj) obj->flags |= PV_FLAG_AUTOFLUSH;
                if (fp) setvbuf(fp, NULL, _IONBF, 0);
            } else {
                if (obj) obj->flags &= ~PV_FLAG_AUTOFLUSH;
            }
        }
        return perl_alloc_int(old);
    }
    if (strcmp(method, "flush") == 0) {
        if (fp) fflush(fp);
        return perl_alloc_int(0);
    }
    if (strcmp(method, "sync") == 0) {
        if (fp) { fflush(fp); fsync(fileno(fp)); }
        return perl_alloc_int(0);
    }
    if (strcmp(method, "print") == 0 || strcmp(method, "say") == 0) {
        long long i;
        for (i = 0; args && i < args->len; i++)
            perl_print_fh(obj, args->elems[i]);
        if (strcmp(method, "say") == 0) {
            PerlValue *nl = perl_alloc_string("\n");
            perl_print_fh(obj, nl);
            perl_free(nl);
        }
        if (obj && (obj->flags & PV_FLAG_AUTOFLUSH) && fp) fflush(fp);
        return perl_alloc_int(1);
    }
    if (strcmp(method, "printf") == 0) {
        /* fall back to concatenating sprintf via print of first+rest as raw */
        if (args && args->len) {
            PerlValue *fmt = args->elems[0];
            perl_print_fh(obj, fmt);
            long long i;
            for (i = 1; i < args->len; i++)
                perl_print_fh(obj, args->elems[i]);
        }
        if (obj && (obj->flags & PV_FLAG_AUTOFLUSH) && fp) fflush(fp);
        return perl_alloc_int(1);
    }
    if (strcmp(method, "close") == 0) {
        perl_close_fh(obj);
        return perl_alloc_int(1);
    }
    if (strcmp(method, "eof") == 0) {
        if (!fp) return perl_alloc_int(1);
        return perl_alloc_int(feof(fp) ? 1 : 0);
    }
    if (strcmp(method, "fileno") == 0) {
        if (!fp) return perl_alloc_undef();
        return perl_alloc_int(fileno(fp));
    }
    if (strcmp(method, "opened") == 0)
        return perl_alloc_bool(fp ? 1 : 0);
    if (strcmp(method, "error") == 0)
        return perl_alloc_int(fp && ferror(fp) ? 1 : 0);
    if (strcmp(method, "clearerr") == 0) {
        if (fp) clearerr(fp);
        return perl_alloc_undef();
    }
    if (strcmp(method, "binmode") == 0)
        return perl_alloc_int(1);
    if (strcmp(method, "seek") == 0) {
        long long off = args && args->len ? perl_to_int(args->elems[0]) : 0;
        int wh = args && args->len > 1 ? (int)perl_to_int(args->elems[1]) : SEEK_SET;
        if (!fp) return perl_alloc_undef();
        return perl_alloc_int(fseek(fp, (long)off, wh) == 0 ? 1 : 0);
    }
    if (strcmp(method, "tell") == 0) {
        if (!fp) return perl_alloc_int(-1);
        return perl_alloc_int((long long)ftell(fp));
    }
    if (strcmp(method, "truncate") == 0) {
        long long off = args && args->len ? perl_to_int(args->elems[0]) : 0;
        if (!fp) return perl_alloc_undef();
        fflush(fp);
        return perl_alloc_int(ftruncate(fileno(fp), (off_t)off) == 0 ? 1 : 0);
    }
    if (strcmp(method, "read") == 0 || strcmp(method, "sysread") == 0) {
        PerlValue *buf = args && args->len ? args->elems[0] : NULL;
        long long want = args && args->len > 1 ? perl_to_int(args->elems[1]) : 0;
        long long off = args && args->len > 2 ? perl_to_int(args->elems[2]) : 0;
        char *tmp;
        size_t got;
        if (!fp || !buf || want < 0) return perl_alloc_undef();
        tmp = malloc((size_t)want);
        got = fread(tmp, 1, (size_t)want, fp);
        {
            long long oldn = 0;
            char *old = perl_to_string_dup_len(buf, &oldn);
            long long newn = off + (long long)got;
            char *nbuf;
            if (off < 0) off = 0;
            if (oldn < off) {
                nbuf = calloc((size_t)newn + 1, 1);
                if (old && oldn > 0) memcpy(nbuf, old, (size_t)oldn);
            } else {
                nbuf = malloc((size_t)newn + 1);
                if (old && off > 0) memcpy(nbuf, old, (size_t)off);
            }
            memcpy(nbuf + off, tmp, got);
            nbuf[newn] = '\0';
            if (buf->tag == PERL_STRING && buf->sval) free(buf->sval);
            buf->tag = PERL_STRING;
            buf->sval = nbuf;
            buf->slen = newn;
            free(old);
        }
        free(tmp);
        return perl_alloc_int((long long)got);
    }
    if (strcmp(method, "syswrite") == 0 || strcmp(method, "write") == 0) {
        PerlValue *buf = args && args->len ? args->elems[0] : NULL;
        long long ln = 0;
        char *s = buf ? perl_to_string_dup_len(buf, &ln) : NULL;
        long long want = args && args->len > 1 ? perl_to_int(args->elems[1]) : ln;
        long long off = args && args->len > 2 ? perl_to_int(args->elems[2]) : 0;
        size_t w;
        if (!fp || !s) { free(s); return perl_alloc_undef(); }
        if (off > ln) off = ln;
        if (want > ln - off) want = ln - off;
        w = fwrite(s + off, 1, (size_t)want, fp);
        if (obj && (obj->flags & PV_FLAG_AUTOFLUSH)) fflush(fp);
        free(s);
        return perl_alloc_int((long long)w);
    }
    if (strcmp(method, "blocking") == 0) {
        int fd, fl;
        if (!fp) return perl_alloc_undef();
        fd = fileno(fp);
        fl = fcntl(fd, F_GETFL, 0);
        if (args && args->len) {
            if (nst_truth(args->elems[0])) fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
            else fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        }
        return perl_alloc_int((fl & O_NONBLOCK) ? 0 : 1);
    }
    if (strcmp(method, "accept") == 0) {
        struct sockaddr_in sin;
        socklen_t sl = sizeof sin;
        int nfd, fd;
        FILE *nfp;
        PerlValue *nfh;
        if (!fp) return perl_alloc_undef();
        fd = fileno(fp);
        nfd = accept(fd, (struct sockaddr *)&sin, &sl);
        if (nfd < 0) return perl_alloc_undef();
        nfp = fdopen(nfd, "r+");
        if (!nfp) { close(nfd); return perl_alloc_undef(); }
        setvbuf(nfp, NULL, _IONBF, 0);
        nfh = nst_new_fh(nfp, cls ? cls : "IO::Socket::INET");
        nfh->flags |= PV_FLAG_AUTOFLUSH;
        return nfh;
    }
    if (strcmp(method, "peerhost") == 0) return nst_sockname(obj, 1, 0);
    if (strcmp(method, "peerport") == 0) return nst_sockname(obj, 1, 1);
    if (strcmp(method, "sockhost") == 0) return nst_sockname(obj, 0, 0);
    if (strcmp(method, "sockport") == 0) return nst_sockname(obj, 0, 1);
    if (strcmp(method, "connected") == 0) {
        PerlValue *p = nst_sockname(obj, 1, 0);
        int ok = p && p->tag != PERL_UNDEF;
        perl_free(p);
        return perl_alloc_int(ok ? 1 : 0);
    }
    if (strcmp(method, "sockdomain") == 0) return perl_alloc_int(AF_INET);
    if (strcmp(method, "socktype") == 0) return perl_alloc_int(SOCK_STREAM);
    if (strcmp(method, "protocol") == 0) return perl_alloc_int(IPPROTO_TCP);
    if (strcmp(method, "shutdown") == 0) {
        int how = args && args->len ? (int)perl_to_int(args->elems[0]) : SHUT_RDWR;
        if (!fp) return perl_alloc_undef();
        return perl_alloc_int(shutdown(fileno(fp), how) == 0 ? 1 : 0);
    }
    return NULL; /* not handled */
}

/* ── Wave 4/5: Getopt::Std, ParseWords, File::Compare/stat, version,
   HTTP::Tiny, autodie ─────────────────────────────────────────────────── */

static int s_autodie = 0;
void perl_autodie_enable(long long on) { s_autodie = on ? 1 : 0; }
int  perl_autodie_enabled(void) { return s_autodie; }

static PerlHash *nst_href(PerlValue *v) {
    if (!v) return NULL;
    if (v->tag == PERL_REF_HASH) return (PerlHash *)v->pval;
    return NULL;
}

static PerlValue *nst_hget(PerlValue *obj, const char *k) {
    PerlHash *h = nst_href(obj);
    if (!h) return perl_alloc_undef();
    PerlValue *r = perl_hash_get_str_ref(h, k);
    return r ? perl_clone(r) : perl_alloc_undef();
}

static void nst_hset(PerlHash *h, const char *k, PerlValue *v) {
    perl_hash_set_str(h, k, v);
}

static void nst_opt_store(PerlValue *dest, const char *pkg, char letter, PerlValue *val) {
    char key[8];
    snprintf(key, sizeof key, "%c", letter);
    if (dest && dest->tag == PERL_REF_HASH) {
        nst_hset((PerlHash *)dest->pval, key, val);
        return;
    }
    char glob[256];
    snprintf(glob, sizeof glob, "%s::opt_%c", pkg && pkg[0] ? pkg : "main", letter);
    PerlValue *cell = perl_glob_get_scalar(glob);
    perl_assign(cell, val);
}

PerlValue *perl_getopt_std(PerlValue *spec_pv, PerlValue *dest, PerlArray *argv,
                           PerlValue *pkg_pv, int is_getopts) {
    char *spec = spec_pv ? perl_to_string_dup(spec_pv) : strdup("");
    char *pkg = pkg_pv ? perl_to_string_dup(pkg_pv) : strdup("main");
    int ok = 1;
    long long idx = 0, n = argv ? argv->len : 0;
    (void)is_getopts;
    while (idx < n) {
        char *tok = perl_to_string_dup(argv->elems[idx]);
        if (!tok || tok[0] != '-' || tok[1] == '\0') { free(tok); break; }
        if (strcmp(tok, "--") == 0) {
            perl_free(argv->elems[idx]);
            for (long long j = idx; j + 1 < n; j++) argv->elems[j] = argv->elems[j + 1];
            argv->len--;
            free(tok);
            break;
        }
        const char *p = tok + 1;
        int consumed_tok = 1, consumed_next = 0;
        PerlValue *nextv = NULL;
        while (*p) {
            char letter = *p++;
            const char *sp = strchr(spec, letter);
            int needs_arg = 0;
            if (sp && sp[1] == ':') needs_arg = 1;
            else if (!sp) {
                fprintf(stderr, "Unknown option: %c\n", letter);
                ok = 0;
                continue;
            }
            if (needs_arg) {
                const char *raw = NULL;
                if (*p) { raw = p; p += strlen(p); }
                else if (idx + 1 < n) {
                    raw = perl_to_string(argv->elems[idx + 1]);
                    consumed_next = 1;
                } else { ok = 0; break; }
                PerlValue *v = perl_alloc_string(raw ? raw : "");
                nst_opt_store(dest, pkg, letter, v);
                perl_free(v);
            } else {
                PerlValue *v = perl_alloc_int(1);
                nst_opt_store(dest, pkg, letter, v);
                perl_free(v);
            }
        }
        free(tok);
        long long drop = consumed_tok + consumed_next;
        for (long long k = 0; k < drop; k++) {
            perl_free(argv->elems[idx]);
            for (long long j = idx; j + 1 < n; j++) argv->elems[j] = argv->elems[j + 1];
            argv->len--;
            n = argv->len;
        }
        (void)nextv;
    }
    free(spec); free(pkg);
    return perl_alloc_int(ok ? 1 : 0);
}

/* Text::ParseWords — whitespace or single-char delimiter, quoted fields. */
static void nst_push_field(PerlArray *out, const char *s, size_t n, int keep) {
    (void)keep;
    char *buf = malloc(n + 1);
    memcpy(buf, s, n); buf[n] = '\0';
    PerlValue *v = perl_alloc_string_len(buf, (long long)n);
    perl_array_push(out, v);
    perl_free(v);
    free(buf);
}

static int nst_is_delim(char c, const char *delim, int ws) {
    if (ws) return c == ' ' || c == '\t' || c == '\n' || c == '\r';
    return delim && strchr(delim, c) != NULL;
}

PerlArray *perl_parsewords(PerlValue *delim_pv, PerlValue *keep_pv, PerlArray *texts) {
    char *delim = delim_pv ? perl_to_string_dup(delim_pv) : strdup(" ");
    int keep = keep_pv ? (int)perl_to_int(keep_pv) : 0;
    int ws = 0;
    if (!delim[0] || strcmp(delim, " ") == 0 || strcmp(delim, "\\s+") == 0) ws = 1;
    PerlArray *out = perl_array_new();
    long long ti;
    for (ti = 0; texts && ti < texts->len; ti++) {
        long long ln = 0;
        char *s = perl_to_string_dup_len(texts->elems[ti], &ln);
        long long i = 0;
        while (i < ln) {
            while (i < ln && nst_is_delim(s[i], delim, ws)) i++;
            if (i >= ln) break;
            char quote = 0;
            if (s[i] == '"' || s[i] == '\'') { quote = s[i]; i++; }
            char buf[8192];
            size_t b = 0;
            if (keep && quote && b < sizeof(buf) - 1) buf[b++] = quote;
            while (i < ln) {
                if (quote) {
                    if (s[i] == '\\' && i + 1 < ln) {
                        i++;
                        if (b < sizeof(buf) - 1) buf[b++] = s[i++];
                        continue;
                    }
                    if (s[i] == quote) {
                        if (keep && b < sizeof(buf) - 1) buf[b++] = s[i];
                        i++;
                        break;
                    }
                    if (b < sizeof(buf) - 1) buf[b++] = s[i++];
                } else {
                    if (nst_is_delim(s[i], delim, ws)) break;
                    if (s[i] == '"' || s[i] == '\'') { quote = s[i]; i++; 
                        if (keep && b < sizeof(buf) - 1) buf[b++] = quote;
                        continue; }
                    if (b < sizeof(buf) - 1) buf[b++] = s[i++];
                }
            }
            nst_push_field(out, buf, b, keep);
        }
        free(s);
    }
    free(delim);
    return out;
}

PerlValue *perl_file_compare(PerlValue *a, PerlValue *b) {
    char *pa = perl_to_string_dup(a), *pb = perl_to_string_dup(b);
    FILE *fa = fopen(pa, "rb"), *fb = fopen(pb, "rb");
    int rc;
    if (!fa || !fb) { rc = -1; goto done; }
    for (;;) {
        int ca = fgetc(fa), cb = fgetc(fb);
        if (ca != cb) { rc = 1; goto done; }
        if (ca == EOF) { rc = 0; goto done; }
    }
done:
    if (fa) fclose(fa);
    if (fb) fclose(fb);
    free(pa); free(pb);
    return perl_alloc_int(rc);
}

static PerlValue *nst_stat_obj(const char *path, int do_lstat) {
    struct stat st;
    PerlHash *h;
    PerlValue *obj;
    int r = do_lstat ? lstat(path, &st) : stat(path, &st);
    if (r != 0) return perl_alloc_undef();
    h = perl_anon_hash_new();
#define STSET(k, v) do { PerlValue *_x = perl_alloc_int((long long)(v)); nst_hset(h, k, _x); perl_free(_x); } while (0)
    STSET("dev", st.st_dev);
    STSET("ino", st.st_ino);
    STSET("mode", st.st_mode);
    STSET("nlink", st.st_nlink);
    STSET("uid", st.st_uid);
    STSET("gid", st.st_gid);
    STSET("rdev", st.st_rdev);
    STSET("size", st.st_size);
    STSET("atime", st.st_atime);
    STSET("mtime", st.st_mtime);
    STSET("ctime", st.st_ctime);
    STSET("blksize", st.st_blksize);
    STSET("blocks", st.st_blocks);
#undef STSET
    obj = perl_ref_hash(h);
    if (obj->blessed_class) free(obj->blessed_class);
    obj->blessed_class = strdup("File::stat");
    return obj;
}

PerlValue *perl_file_stat(PerlValue *path, int do_lstat) {
    char *p = perl_to_string_dup(path);
    PerlValue *r = nst_stat_obj(p ? p : "", do_lstat);
    free(p);
    return r;
}

static PerlValue *nst_ver_from_str(const char *s) {
    int qv = 0, a = 0, b = 0, c = 0;
    const char *p = s ? s : "";
    char orig[128], norm[64], numbuf[64];
    PerlHash *h;
    PerlValue *obj, *sv;
    double num;
    snprintf(orig, sizeof orig, "%s", p);
    if (*p == 'v') { qv = 1; p++; }
    sscanf(p, "%d.%d.%d", &a, &b, &c);
    num = (double)a + (double)b / 1000.0 + (double)c / 1000000.0;
    snprintf(norm, sizeof norm, "v%d.%d.%d", a, b, c);
    snprintf(numbuf, sizeof numbuf, "%.6f", num);
    h = perl_anon_hash_new();
    sv = perl_alloc_string(orig); nst_hset(h, "s", sv); perl_free(sv);
    sv = perl_alloc_string(norm); nst_hset(h, "nstr", sv); perl_free(sv);
    sv = perl_alloc_float(num); nst_hset(h, "num", sv); perl_free(sv);
    sv = perl_alloc_int(qv); nst_hset(h, "qv", sv); perl_free(sv);
    obj = perl_ref_hash(h);
    if (obj->blessed_class) free(obj->blessed_class);
    obj->blessed_class = strdup("version");
    return obj;
}

PerlValue *perl_version_parse(PerlValue *s) {
    char *p = perl_to_string_dup(s);
    PerlValue *r = nst_ver_from_str(p);
    free(p);
    return r;
}

PerlValue *perl_ver_ovl_str(PerlValue *self) {
    return nst_hget(self, "s");
}

PerlValue *perl_ver_ovl_cmp(PerlValue *a, PerlValue *b) {
    double na, nb;
    PerlValue *va, *vb;
    va = nst_hget(a, "num");
    na = perl_to_float(va); perl_free(va);
    if (b && b->blessed_class && strcmp(b->blessed_class, "version") == 0) {
        vb = nst_hget(b, "num");
        nb = perl_to_float(vb); perl_free(vb);
    } else {
        char *s = perl_to_string_dup(b);
        PerlValue *tmp = nst_ver_from_str(s);
        free(s);
        vb = nst_hget(tmp, "num");
        nb = perl_to_float(vb); perl_free(vb); perl_free(tmp);
    }
    if (na < nb) return perl_alloc_int(-1);
    if (na > nb) return perl_alloc_int(1);
    return perl_alloc_int(0);
}

/* HTTP::Tiny — HTTP/1.0 GET/HEAD/POST, no TLS. */
static int nst_parse_url(const char *url, char *host, int *port, char *path, int *ssl) {
    const char *p = url ? url : "";
    *ssl = 0; *port = 80;
    snprintf(path, 1024, "/");
    host[0] = 0;
    if (strncmp(p, "https://", 8) == 0) { *ssl = 1; *port = 443; p += 8; }
    else if (strncmp(p, "http://", 7) == 0) p += 7;
    {
        const char *slash = strchr(p, '/');
        const char *colon;
        size_t hl;
        if (!slash) slash = p + strlen(p);
        colon = memchr(p, ':', (size_t)(slash - p));
        if (colon) {
            hl = (size_t)(colon - p);
            *port = atoi(colon + 1);
        } else hl = (size_t)(slash - p);
        if (hl >= 255) hl = 254;
        memcpy(host, p, hl); host[hl] = 0;
        if (*slash) snprintf(path, 1024, "%s", slash);
    }
    return host[0] ? 1 : 0;
}

static PerlValue *nst_http_resp(int status, const char *reason, const char *content,
                                const char *url) {
    PerlHash *h = perl_anon_hash_new();
    PerlValue *v, *obj;
    PerlHash *hdr;
    v = perl_alloc_int(status); nst_hset(h, "status", v); perl_free(v);
    v = perl_alloc_string(reason ? reason : ""); nst_hset(h, "reason", v); perl_free(v);
    v = perl_alloc_bool(status >= 200 && status < 300); nst_hset(h, "success", v); perl_free(v);
    v = perl_alloc_string(content ? content : ""); nst_hset(h, "content", v); perl_free(v);
    v = perl_alloc_string(url ? url : ""); nst_hset(h, "url", v); perl_free(v);
    hdr = perl_anon_hash_new();
    v = perl_ref_hash(hdr); nst_hset(h, "headers", v); perl_free(v);
    obj = perl_ref_hash(h);
    return obj;
}

static PerlValue *nst_http_request(PerlHash *self, const char *method, const char *url,
                                   PerlValue *content) {
    char host[256], path[1024], req[4096], buf[8192];
    int port, ssl, fd, n, total = 0;
    struct sockaddr_in sin;
    struct hostent *he;
    FILE *fp;
    char *body = NULL;
    int status = 599;
    char reason[128] = "Internal Exception";
    char resp[65536];
    size_t resp_n = 0;
    double timeout = 60;
    PerlValue *tv;
    (void)self;
    if (!nst_parse_url(url, host, &port, path, &ssl) || ssl)
        return nst_http_resp(599, "Internal Exception", "", url);
    tv = self ? perl_hash_get_str_ref(self, "timeout") : NULL;
    if (tv) timeout = perl_to_float(tv);
    he = gethostbyname(host);
    if (!he || !he->h_addr_list || !he->h_addr_list[0])
        return nst_http_resp(599, "Internal Exception", "", url);
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return nst_http_resp(599, "Internal Exception", "", url);
    {
        struct timeval tvt;
        tvt.tv_sec = (long)timeout; tvt.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tvt, sizeof tvt);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tvt, sizeof tvt);
    }
    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = htons((uint16_t)port);
    memcpy(&sin.sin_addr, he->h_addr_list[0], 4);
    if (connect(fd, (struct sockaddr *)&sin, sizeof sin) != 0) {
        close(fd);
        return nst_http_resp(599, "Internal Exception", "", url);
    }
    {
        long long clen = 0;
        char *cdata = NULL;
        if (content) cdata = perl_to_string_dup_len(content, &clen);
        if (cdata && clen > 0)
            snprintf(req, sizeof req,
                     "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: HTTP-Tiny/0.096\r\n"
                     "Content-Length: %lld\r\nConnection: close\r\n\r\n",
                     method, path, host, clen);
        else
            snprintf(req, sizeof req,
                     "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: HTTP-Tiny/0.096\r\n"
                     "Connection: close\r\n\r\n",
                     method, path, host);
        send(fd, req, strlen(req), 0);
        if (cdata && clen > 0) send(fd, cdata, (size_t)clen, 0);
        free(cdata);
    }
    while ((n = (int)recv(fd, buf, sizeof buf, 0)) > 0) {
        if (resp_n + (size_t)n > sizeof(resp) - 1) n = (int)(sizeof(resp) - 1 - resp_n);
        if (n <= 0) break;
        memcpy(resp + resp_n, buf, (size_t)n);
        resp_n += (size_t)n;
        if (resp_n >= sizeof(resp) - 1) break;
        total += n;
    }
    close(fd);
    resp[resp_n] = 0;
    {
        char *hdr_end = strstr(resp, "\r\n\r\n");
        char *line = resp;
        if (sscanf(line, "HTTP/%*s %d %127[^\r\n]", &status, reason) < 1)
            status = 599;
        if (hdr_end) body = hdr_end + 4;
        else body = resp;
    }
    return nst_http_resp(status, reason, body ? body : "", url);
}

PerlValue *perl_http_tiny_new(PerlArray *args) {
    PerlHash *h = perl_anon_hash_new();
    PerlValue *v, *obj;
    long long i;
    v = perl_alloc_string("HTTP-Tiny/0.096"); nst_hset(h, "agent", v); perl_free(v);
    v = perl_alloc_int(60); nst_hset(h, "timeout", v); perl_free(v);
    if (args) {
        for (i = 0; i + 1 < args->len; i += 2) {
            char *k = perl_to_string_dup(args->elems[i]);
            nst_hset(h, k, args->elems[i + 1]);
            free(k);
        }
    }
    obj = perl_ref_hash(h);
    if (obj->blessed_class) free(obj->blessed_class);
    obj->blessed_class = strdup("HTTP::Tiny");
    return obj;
}

PerlValue *perl_wave45_method(PerlValue *obj, const char *method, PerlArray *args) {
    const char *cls = NULL;
    if (!method) return NULL;
    if (obj && obj->tag == PERL_STRING && obj->sval) cls = obj->sval;
    else if (obj && obj->blessed_class) cls = obj->blessed_class;
    if (!cls) return NULL;

    if (strcmp(cls, "File::stat") == 0) {
        static const char *fields[] = {
            "dev","ino","mode","nlink","uid","gid","rdev","size",
            "atime","mtime","ctime","blksize","blocks", NULL
        };
        int i;
        if (obj->tag == PERL_STRING) return NULL;
        for (i = 0; fields[i]; i++)
            if (strcmp(method, fields[i]) == 0) return nst_hget(obj, method);
        return NULL;
    }
    if (strcmp(cls, "version") == 0) {
        if (obj->tag == PERL_STRING &&
            (strcmp(method, "parse") == 0 || strcmp(method, "new") == 0 ||
             strcmp(method, "declare") == 0 || strcmp(method, "qv") == 0)) {
            PerlValue *s = args && args->len ? args->elems[0] : perl_alloc_string("0");
            return perl_version_parse(s);
        }
        if (obj->tag != PERL_STRING) {
            if (strcmp(method, "numify") == 0) return nst_hget(obj, "num");
            if (strcmp(method, "normal") == 0) return nst_hget(obj, "nstr");
            if (strcmp(method, "stringify") == 0) return nst_hget(obj, "s");
            if (strcmp(method, "is_qv") == 0) return nst_hget(obj, "qv");
        }
        return NULL;
    }
    if (strcmp(cls, "HTTP::Tiny") == 0) {
        if (obj->tag == PERL_STRING && strcmp(method, "new") == 0)
            return perl_http_tiny_new(args);
        if (strcmp(method, "can_ssl") == 0)
            return perl_alloc_bool(nst_can_ssl()); /* host OpenSSL usable? (dlopen libssl) */
        if (obj->tag != PERL_STRING) {
            PerlHash *self = nst_href(obj);
            const char *mth = method;
            char *url;
            PerlValue *content = NULL;
            if (strcmp(method, "can_ssl") == 0) return perl_alloc_bool(nst_can_ssl());
            if (strcmp(method, "get") == 0 || strcmp(method, "head") == 0 ||
                strcmp(method, "post") == 0 || strcmp(method, "put") == 0 ||
                strcmp(method, "delete") == 0) {
                if (strcmp(method, "get") == 0) mth = "GET";
                else if (strcmp(method, "head") == 0) mth = "HEAD";
                else if (strcmp(method, "post") == 0) mth = "POST";
                else if (strcmp(method, "put") == 0) mth = "PUT";
                else mth = "DELETE";
                url = args && args->len ? perl_to_string_dup(args->elems[0]) : strdup("/");
                if (args && args->len > 1 && nst_href(args->elems[1])) {
                    PerlValue *c = perl_hash_get_str_ref(nst_href(args->elems[1]), "content");
                    if (c) content = c;
                }
                {
                    PerlValue *r = nst_http_request(self, mth, url, content);
                    free(url);
                    return r;
                }
            }
            if (strcmp(method, "request") == 0) {
                char *meth = args && args->len ? perl_to_string_dup(args->elems[0]) : strdup("GET");
                url = args && args->len > 1 ? perl_to_string_dup(args->elems[1]) : strdup("/");
                if (args && args->len > 2 && nst_href(args->elems[2])) {
                    PerlValue *c = perl_hash_get_str_ref(nst_href(args->elems[2]), "content");
                    if (c) content = c;
                }
                {
                    PerlValue *r = nst_http_request(self, meth, url, content);
                    free(meth); free(url);
                    return r;
                }
            }
        }
        return NULL;
    }
    {
        PerlValue *extra = perl_stdlib_method(obj, method, args);
        if (extra) return extra;
    }
    return NULL;
}

/* ── MIME::QuotedPrint ───────────────────────────────────────────────────── */

PerlValue *perl_encode_qp(PerlValue *data, PerlValue *eol) {
    long long ln = 0;
    char *s = data ? perl_to_string_dup_len(data, &ln) : strdup("");
    const char *nl = "\n";
    size_t cap = (size_t)ln * 3 + 8, o = 0, col = 0;
    char *out = malloc(cap ? cap : 8);
    long long i;
    if (eol && eol->tag != PERL_UNDEF) {
        const char *e = perl_to_string(eol);
        if (e && e[0]) nl = e;
    }
    for (i = 0; i < ln; i++) {
        unsigned char c = (unsigned char)s[i];
        int enc = 0;
        if (c == '\n') {
            out[o++] = '\n'; col = 0;
            continue;
        }
        if (c == '=' || c < 32 || c > 126 || c == 127) enc = 1;
        else if (c == ' ' || c == '\t') {
            /* Trailing whitespace at line end (rest of the input line up to
               the next \n or EOF is all spaces/tabs) is encoded — real QP
               does this even at EOF, where the appended final soft break
               creates the line end. An interior space stays literal. */
            long long j = i + 1;
            while (j < ln && s[j] != '\n' &&
                   ((s[j] == ' ') || (s[j] == '\t'))) j++;
            if (j >= ln || s[j] == '\n') enc = 1;
        }
        {
            int need = enc ? 3 : 1;
            if (col + need > 75 && col > 0) {
                out[o++] = '=';
                {
                    const char *p;
                    for (p = nl; *p; p++) out[o++] = *p;
                }
                col = 0;
            }
        }
        if (enc) {
            snprintf(out + o, 4, "=%02X", c);
            o += 3; col += 3;
        } else {
            out[o++] = (char)c; col++;
        }
        if (o + 8 >= cap) { cap *= 2; out = realloc(out, cap); }
    }
    /* Real MIME::QuotedPrint appends a trailing soft break ("=" + eol)
       when the input is non-empty and does not end in a newline
       (encode_qp("c") → "c=\n"; encode_qp("") → ""). */
    if (ln > 0 && s[ln - 1] != '\n') {
        if (o + 8 >= cap) { cap *= 2; out = realloc(out, cap); }
        out[o++] = '=';
        for (const char *p = nl; *p; p++) out[o++] = *p;
    }
    out[o] = 0;
    {
        PerlValue *r = perl_alloc_string_len(out, (long long)o);
        free(out); free(s);
        return r;
    }
}

PerlValue *perl_decode_qp(PerlValue *data) {
    long long ln = 0;
    char *s = data ? perl_to_string_dup_len(data, &ln) : strdup("");
    char *out = malloc((size_t)ln + 1);
    long long i, o = 0;
    for (i = 0; i < ln; i++) {
        if (s[i] == '=' && i + 1 < ln && (s[i+1] == '\n' || s[i+1] == '\r')) {
            i++;
            if (i < ln && s[i] == '\r') i++;
            if (i < ln && s[i] == '\n') { /* skip */ }
            continue;
        }
        if (s[i] == '=' && i + 2 < ln && isxdigit((unsigned char)s[i+1]) &&
            isxdigit((unsigned char)s[i+2])) {
            int v = 0;
            sscanf(s + i + 1, "%2x", &v);
            out[o++] = (char)v;
            i += 2;
        } else {
            out[o++] = s[i];
        }
    }
    out[o] = 0;
    {
        PerlValue *r = perl_alloc_string_len(out, o);
        free(out); free(s);
        return r;
    }
}

/* ── Text::Tabs ──────────────────────────────────────────────────────────── */

static int nst_tabstop(void) {
    PerlValue *c = perl_glob_get_scalar("Text::Tabs::tabstop");
    long long n = c ? perl_to_int(c) : 8;
    if (n <= 0) n = 8;
    return (int)n;
}

PerlValue *perl_tabs_expand(PerlArray *texts) {
    int ts = nst_tabstop();
    PerlArray *out = perl_array_new();
    long long ti;
    for (ti = 0; texts && ti < texts->len; ti++) {
        long long ln = 0, i, col = 0;
        char *s = perl_to_string_dup_len(texts->elems[ti], &ln);
        size_t cap = (size_t)ln * (size_t)ts + 8, o = 0;
        char *b = malloc(cap);
        for (i = 0; i < ln; i++) {
            if (s[i] == '\n') { b[o++] = '\n'; col = 0; }
            else if (s[i] == '\t') {
                int n = ts - (int)(col % ts);
                if (n <= 0) n = ts;
                while (n--) { b[o++] = ' '; col++; if (o + 2 >= cap) { cap *= 2; b = realloc(b, cap); } }
            } else { b[o++] = s[i]; col++; }
            if (o + 8 >= cap) { cap *= 2; b = realloc(b, cap); }
        }
        {
            PerlValue *v = perl_alloc_string_len(b, (long long)o);
            perl_array_push(out, v); perl_free(v);
        }
        free(b); free(s);
    }
    return perl_array_to_list_return(out);
}

PerlValue *perl_tabs_unexpand(PerlArray *texts) {
    /* keep simple: return expand inverse is hard; pass through spaces of tabstop */
    int ts = nst_tabstop();
    PerlArray *out = perl_array_new();
    long long ti;
    for (ti = 0; texts && ti < texts->len; ti++) {
        long long ln = 0, i, col = 0, sp = 0;
        char *s = perl_to_string_dup_len(texts->elems[ti], &ln);
        size_t cap = (size_t)ln + 8, o = 0;
        char *b = malloc(cap);
        for (i = 0; i < ln; i++) {
            if (s[i] == ' ') { sp++; col++;
                if (col % ts == 0 && sp > 1) { b[o++] = '\t'; sp = 0; }
            } else {
                while (sp--) b[o++] = ' ';
                sp = 0;
                b[o++] = s[i];
                if (s[i] == '\n') col = 0; else col++;
            }
            if (o + 8 >= cap) { cap *= 2; b = realloc(b, cap); }
        }
        while (sp--) b[o++] = ' ';
        {
            PerlValue *v = perl_alloc_string_len(b, (long long)o);
            perl_array_push(out, v); perl_free(v);
        }
        free(b); free(s);
    }
    return perl_array_to_list_return(out);
}

void perl_open_pragma_std_utf8(void) {
    PerlValue *in = perl_get_stdin();
    PerlValue *out = perl_get_stdout();
    PerlValue *err = perl_get_stderr();
    if (in) in->flags |= PV_FLAG_UTF8;
    if (out) out->flags |= PV_FLAG_UTF8;
    if (err) err->flags |= PV_FLAG_UTF8;
}

/* ── CGI ─────────────────────────────────────────────────────────────────── */

static PerlValue *s_cgi_default = NULL;

static int cgi_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

static char *cgi_unescape(const char *s) {
    size_t n = s ? strlen(s) : 0, o = 0, i;
    char *out = malloc(n + 1);
    for (i = 0; i < n; i++) {
        if (s[i] == '+') out[o++] = ' ';
        else if (s[i] == '%' && i + 2 < n) {
            out[o++] = (char)((cgi_hex(s[i+1]) << 4) | cgi_hex(s[i+2]));
            i += 2;
        } else out[o++] = s[i];
    }
    out[o] = 0;
    return out;
}

static char *cgi_escape(const char *s, long long ln) {
    size_t cap = (size_t)ln * 3 + 1, o = 0;
    long long i;
    char *out = malloc(cap);
    for (i = 0; i < ln; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
            out[o++] = (char)c;
        else {
            snprintf(out + o, 4, "%%%02X", c);
            o += 3;
        }
    }
    out[o] = 0;
    return out;
}

static void cgi_add_param(PerlHash *h, PerlArray *names, const char *k, const char *v) {
    PerlValue *slot = perl_hash_get_str_ref(h, k);
    PerlArray *av;
    PerlValue *sv, *r;
    if (slot && slot->tag == PERL_REF_ARRAY) av = (PerlArray *)slot->pval;
    else {
        av = perl_anon_array_new();
        r = perl_ref_array(av);
        perl_hash_set_str(h, k, r);
        perl_free(r);
        if (names) {
            PerlValue *nk = perl_alloc_string(k);
            perl_array_push(names, nk);
            perl_free(nk);
        }
    }
    sv = perl_alloc_string(v ? v : "");
    perl_array_push(av, sv);
    perl_free(sv);
}

static void cgi_parse_qs(PerlHash *h, PerlArray *names, const char *qs) {
    char *dup, *save, *tok;
    if (!qs || !qs[0]) return;
    dup = strdup(qs);
    for (tok = strtok_r(dup, "&;", &save); tok; tok = strtok_r(NULL, "&;", &save)) {
        char *eq = strchr(tok, '=');
        char *k, *v;
        if (eq) { *eq = 0; k = cgi_unescape(tok); v = cgi_unescape(eq + 1); }
        else { k = cgi_unescape(tok); v = strdup(""); }
        cgi_add_param(h, names, k, v);
        free(k); free(v);
    }
    free(dup);
}

static PerlValue *cgi_opt(PerlArray *args, const char *key) {
    long long i;
    if (!args) return NULL;
    for (i = 0; i + 1 < args->len; i += 2) {
        char *k = perl_to_string_dup(args->elems[i]);
        int hit = 0;
        if (k) {
            const char *p = k;
            if (*p == '-') p++;
            hit = strcasecmp(p, key) == 0;
        }
        free(k);
        if (hit) return args->elems[i + 1];
    }
    return NULL;
}

static PerlValue *nst_cgi_new(PerlArray *args) {
    PerlHash *h = perl_anon_hash_new();
    PerlHash *params = perl_anon_hash_new();
    PerlArray *names = perl_anon_array_new();
    PerlValue *obj, *pr, *nr, *v;
    const char *qs = getenv("QUERY_STRING");
    const char *rm = getenv("REQUEST_METHOD");
    if (args && args->len == 1 && args->elems[0]->tag == PERL_STRING) {
        char *s = perl_to_string_dup(args->elems[0]);
        cgi_parse_qs(params, names, s);
        free(s);
    } else if (qs) {
        cgi_parse_qs(params, names, qs);
    }
    pr = perl_ref_hash(params);
    perl_hash_set_str(h, "params", pr);
    perl_free(pr);
    nr = perl_ref_array(names);
    perl_hash_set_str(h, "names", nr);
    perl_free(nr);
    v = perl_alloc_string(rm ? rm : "");
    perl_hash_set_str(h, "method", v); perl_free(v);
    obj = perl_ref_hash(h);
    if (obj->blessed_class) free(obj->blessed_class);
    obj->blessed_class = strdup("CGI");
    /* the caller frees the returned value after copying it: keep our own */
    if (s_cgi_default) perl_free(s_cgi_default);
    s_cgi_default = perl_clone(obj);
    return obj;
}

static PerlHash *cgi_params(PerlValue *obj) {
    PerlHash *h = nst_href(obj);
    PerlValue *p;
    if (!h) return NULL;
    p = perl_hash_get_str_ref(h, "params");
    return nst_href(p);
}

static PerlValue *cgi_header(PerlArray *args) {
    const char *type = "text/html";
    const char *charset = "ISO-8859-1";
    PerlValue *tv = cgi_opt(args, "type");
    PerlValue *cv = cgi_opt(args, "charset");
    PerlValue *cookie = cgi_opt(args, "cookie");
    char buf[1024];
    size_t n = 0;
    if (!tv && args && args->len == 1 && args->elems[0]->tag == PERL_STRING)
        tv = args->elems[0];
    if (tv) type = perl_to_string(tv);
    if (cv) charset = perl_to_string(cv);
    if (cookie) {
        char *cs = perl_to_string_dup(cookie);
        n += (size_t)snprintf(buf + n, sizeof buf - n, "Set-Cookie: %s\r\n", cs);
        free(cs);
    }
    n += (size_t)snprintf(buf + n, sizeof buf - n,
                          "Content-Type: %s; charset=%s\r\n\r\n", type, charset);
    return perl_alloc_string_len(buf, (long long)n);
}

static PerlValue *cgi_tag(const char *tag, PerlArray *args, int empty) {
    char buf[4096];
    size_t n = 0;
    long long i = 0;
    n += (size_t)snprintf(buf + n, sizeof buf - n, "<%s", tag);
    if (args) {
        while (i + 1 < args->len) {
            char *k = perl_to_string_dup(args->elems[i]);
            if (k && k[0] == '-') {
                char *v = perl_to_string_dup(args->elems[i + 1]);
                n += (size_t)snprintf(buf + n, sizeof buf - n, " %s=\"%s\"", k + 1, v ? v : "");
                free(v);
                i += 2;
                free(k);
                continue;
            }
            free(k);
            break;
        }
    }
    if (empty) {
        n += (size_t)snprintf(buf + n, sizeof buf - n, " />");
        return perl_alloc_string_len(buf, (long long)n);
    }
    n += (size_t)snprintf(buf + n, sizeof buf - n, ">");
    for (; args && i < args->len; i++) {
        char *v = perl_to_string_dup(args->elems[i]);
        n += (size_t)snprintf(buf + n, sizeof buf - n, "%s", v ? v : "");
        free(v);
    }
    n += (size_t)snprintf(buf + n, sizeof buf - n, "</%s>", tag);
    return perl_alloc_string_len(buf, (long long)n);
}

static PerlValue *nst_cgi_method(PerlValue *obj, const char *method, PerlArray *args) {
    PerlHash *ph;
    if (!obj) obj = s_cgi_default;
    if (!obj && strcmp(method, "new") != 0) {
        PerlArray *empty = perl_array_new();
        obj = nst_cgi_new(empty);
        perl_array_free_nc(empty);
    }
    ph = cgi_params(obj);
    if (strcmp(method, "param") == 0 || strcmp(method, "multi_param") == 0) {
        int wa = perl_current_wantarray_ctx();
        if (!args || args->len == 0) {
            /* names */
            PerlArray *names = perl_anon_array_new();
            /* iterate keys via perl_hash - use a simple known approach */
            if (ph) {
                /* fall back: we don't have a public keys iterator in a small API;
                   store names as we parse... use perl_hash keys if available */
            }
            (void)names;
            /* Use perl_env? Walk isn't available. Keep names in "names" array on obj. */
            {
                PerlValue *nv = perl_hash_get_str_ref(nst_href(obj), "names");
                if (nv && nv->tag == PERL_REF_ARRAY) {
                    if (wa) return perl_array_to_list_return(nst_list_copy((PerlArray *)nv->pval));
                    {
                        PerlArray *av = (PerlArray *)nv->pval;
                        return av->len ? perl_clone(av->elems[av->len - 1]) : perl_alloc_undef();
                    }
                }
            }
            return wa ? perl_array_to_list_return(perl_anon_array_new()) : perl_alloc_undef();
        }
        {
            char *k = perl_to_string_dup(args->elems[0]);
            PerlValue *slot = ph ? perl_hash_get_str_ref(ph, k) : NULL;
            free(k);
            if (slot && slot->tag == PERL_REF_ARRAY) {
                PerlArray *av = (PerlArray *)slot->pval;
                if (wa) return perl_array_to_list_return(nst_list_copy(av));
                return av->len ? perl_clone(av->elems[0]) : perl_alloc_undef();
            }
            return perl_alloc_undef();
        }
    }
    if (strcmp(method, "header") == 0) return cgi_header(args);
    if (strcmp(method, "request_method") == 0) return nst_hget(obj, "method");
    if (strcmp(method, "query_string") == 0) {
        /* rebuild with ; */
        PerlValue *nv = perl_hash_get_str_ref(nst_href(obj), "names");
        char buf[4096];
        size_t n = 0;
        if (nv && nv->tag == PERL_REF_ARRAY && ph) {
            PerlArray *names = (PerlArray *)nv->pval;
            long long i;
            for (i = 0; i < names->len; i++) {
                char *k = perl_to_string_dup(names->elems[i]);
                PerlValue *slot = perl_hash_get_str_ref(ph, k);
                if (slot && slot->tag == PERL_REF_ARRAY) {
                    PerlArray *av = (PerlArray *)slot->pval;
                    long long j;
                    for (j = 0; j < av->len; j++) {
                        char *v = perl_to_string_dup(av->elems[j]);
                        char *ek = cgi_escape(k, (long long)strlen(k));
                        char *ev = cgi_escape(v, (long long)strlen(v));
                        n += (size_t)snprintf(buf + n, sizeof buf - n, "%s%s=%s",
                                              n ? ";" : "", ek, ev);
                        free(ek); free(ev); free(v);
                    }
                }
                free(k);
            }
        }
        buf[n] = 0;
        return perl_alloc_string_len(buf, (long long)n);
    }
    if (strcmp(method, "escape") == 0) {
        long long ln = 0;
        char *s = args && args->len ? perl_to_string_dup_len(args->elems[0], &ln) : strdup("");
        char *e = cgi_escape(s, ln);
        PerlValue *r = perl_alloc_string(e);
        free(s); free(e);
        return r;
    }
    if (strcmp(method, "unescape") == 0) {
        char *s = args && args->len ? perl_to_string_dup(args->elems[0]) : strdup("");
        char *u = cgi_unescape(s);
        PerlValue *r = perl_alloc_string(u);
        free(s); free(u);
        return r;
    }
    if (strcmp(method, "escapeHTML") == 0) {
        long long ln = 0, i;
        char *s = args && args->len ? perl_to_string_dup_len(args->elems[0], &ln) : strdup("");
        size_t cap = (size_t)ln * 6 + 1, o = 0;
        char *b = malloc(cap);
        for (i = 0; i < ln; i++) {
            if (s[i] == '&') { memcpy(b+o, "&amp;", 5); o += 5; }
            else if (s[i] == '<') { memcpy(b+o, "&lt;", 4); o += 4; }
            else if (s[i] == '>') { memcpy(b+o, "&gt;", 4); o += 4; }
            else if (s[i] == '"') { memcpy(b+o, "&quot;", 6); o += 6; }
            else b[o++] = s[i];
        }
        b[o] = 0;
        {
            PerlValue *r = perl_alloc_string_len(b, (long long)o);
            free(b); free(s);
            return r;
        }
    }
    if (strcmp(method, "cookie") == 0) {
        PerlValue *name = cgi_opt(args, "name");
        PerlValue *val = cgi_opt(args, "value");
        char buf[256];
        char *n = name ? perl_to_string_dup(name) : strdup("");
        char *v = val ? perl_to_string_dup(val) : strdup("");
        snprintf(buf, sizeof buf, "%s=%s; path=/", n, v);
        free(n); free(v);
        return perl_alloc_string(buf);
    }
    if (strcmp(method, "redirect") == 0) {
        PerlValue *uri = cgi_opt(args, "uri");
        if (!uri && args && args->len) uri = args->elems[0];
        char *u = uri ? perl_to_string_dup(uri) : strdup("/");
        char buf[512];
        snprintf(buf, sizeof buf, "Status: 302 Found\r\nLocation: %s\r\n\r\n", u);
        free(u);
        return perl_alloc_string(buf);
    }
    if (strcmp(method, "url") == 0 || strcmp(method, "self_url") == 0) {
        const char *host = getenv("SERVER_NAME");
        const char *script = getenv("SCRIPT_NAME");
        const char *port = getenv("SERVER_PORT");
        char buf[512];
        int abs = cgi_opt(args, "absolute") || cgi_opt(args, "full") ? 1 : 0;
        (void)abs;
        {
            char pb[16] = "";
            if (port && strcmp(port, "80") && strcmp(port, "443"))
                snprintf(pb, sizeof pb, ":%s", port);
            snprintf(buf, sizeof buf, "http://%s%s%s",
                     host ? host : "localhost", pb, script ? script : "");
        }
        if (strcmp(method, "self_url") == 0) {
            PerlValue *qs = nst_cgi_method(obj, "query_string", NULL);
            char *q = perl_to_string_dup(qs);
            if (q && q[0]) { strcat(buf, "?"); strcat(buf, q); }
            free(q); perl_free(qs);
        }
        return perl_alloc_string(buf);
    }
    if (strcmp(method, "script_name") == 0) {
        const char *s = getenv("SCRIPT_NAME");
        return perl_alloc_string(s ? s : "");
    }
    if (strcmp(method, "path_info") == 0) {
        const char *s = getenv("PATH_INFO");
        return perl_alloc_string(s ? s : "");
    }
    {
        static const char *tags[] = {
            "h1","h2","h3","h4","h5","h6","p","b","i","u","em","strong","tt","pre",
            "div","span","li","ul","ol","tr","td","th","table","a","blockquote",
            "address","html","head","title","body","style", NULL
        };
        static const char *emptyt[] = { "br","hr","img","meta", NULL };
        int t;
        for (t = 0; tags[t]; t++)
            if (strcmp(method, tags[t]) == 0) return cgi_tag(method, args, 0);
        for (t = 0; emptyt[t]; t++)
            if (strcmp(method, emptyt[t]) == 0) return cgi_tag(method, args, 1);
    }
    if (strcmp(method, "start_html") == 0) {
        PerlValue *title = cgi_opt(args, "title");
        char *t = title ? perl_to_string_dup(title) : strdup("Untitled");
        char buf[512];
        snprintf(buf, sizeof buf,
                 "<!DOCTYPE html>\n<html><head><title>%s</title></head><body>", t);
        free(t);
        return perl_alloc_string(buf);
    }
    if (strcmp(method, "end_html") == 0)
        return perl_alloc_string("</body></html>");
    if (strcmp(method, "start_form") == 0) {
        PerlValue *act = cgi_opt(args, "action");
        PerlValue *m = cgi_opt(args, "method");
        char *a = act ? perl_to_string_dup(act) : strdup("");
        char *mm = m ? perl_to_string_dup(m) : strdup("POST");
        char buf[256];
        snprintf(buf, sizeof buf, "<form method=\"%s\" action=\"%s\">", mm, a);
        free(a); free(mm);
        return perl_alloc_string(buf);
    }
    if (strcmp(method, "end_form") == 0) return perl_alloc_string("</form>");
    if (strcmp(method, "textfield") == 0 || strcmp(method, "password_field") == 0 ||
        strcmp(method, "hidden") == 0 || strcmp(method, "submit") == 0 ||
        strcmp(method, "textarea") == 0) {
        PerlValue *name = cgi_opt(args, "name");
        PerlValue *val = cgi_opt(args, "value");
        PerlValue *sz = cgi_opt(args, "size");
        char *n = name ? perl_to_string_dup(name) : strdup("");
        char *v = val ? perl_to_string_dup(val) : strdup("");
        char buf[512];
        const char *typ = "text";
        if (strcmp(method, "password_field") == 0) typ = "password";
        if (strcmp(method, "hidden") == 0) typ = "hidden";
        if (strcmp(method, "submit") == 0) typ = "submit";
        if (strcmp(method, "textarea") == 0)
            snprintf(buf, sizeof buf, "<textarea name=\"%s\">%s</textarea>", n, v);
        else if (sz)
            snprintf(buf, sizeof buf, "<input type=\"%s\" name=\"%s\" value=\"%s\" size=\"%lld\" />",
                     typ, n, v, perl_to_int(sz));
        else
            snprintf(buf, sizeof buf, "<input type=\"%s\" name=\"%s\" value=\"%s\" />", typ, n, v);
        free(n); free(v);
        return perl_alloc_string(buf);
    }
    return NULL;
}

PerlValue *perl_cgi_new(PerlArray *args) {
    return nst_cgi_new(args);
}

/* Fix names: wrap cgi_add_param to also push unique names. Redefine via
   recording at parse time. We'll patch cgi_parse to also fill names — see
   nst_cgi_new: after parse, we don't have keys. Add names array during parse. */

PerlValue *perl_cgi_call(const char *name, PerlArray *args) {
    const char *bare = name ? strrchr(name, ':') : NULL;
    if (bare && bare[1]) name = bare + 1;
    if (strcmp(name, "new") == 0) return perl_cgi_new(args);
    if (!s_cgi_default) {
        PerlArray *empty = perl_array_new();
        perl_cgi_new(empty);
        perl_array_free_nc(empty);
    }
    return nst_cgi_method(s_cgi_default, name, args);
}

/* ── Term::ReadLine / IO::Select / SelectSaver / IO::Pipe ─────────────── */

static PerlValue *nst_readline_new(PerlArray *args) {
    PerlHash *h = perl_anon_hash_new();
    PerlValue *obj, *v, *hist;
    const char *nm = args && args->len ? perl_to_string(args->elems[0]) : "perl";
    v = perl_alloc_string(nm); perl_hash_set_str(h, "name", v); perl_free(v);
    v = perl_alloc_string("Term::ReadLine::Stub");
    perl_hash_set_str(h, "impl", v); perl_free(v);
    hist = perl_ref_array(perl_anon_array_new());
    perl_hash_set_str(h, "hist", hist); perl_free(hist);
    obj = perl_ref_hash(h);
    if (obj->blessed_class) free(obj->blessed_class);
    obj->blessed_class = strdup("Term::ReadLine::Stub");
    return obj;
}

static PerlValue *nst_select_new(PerlArray *args) {
    PerlHash *h = perl_anon_hash_new();
    PerlArray *hs = perl_anon_array_new();
    PerlValue *obj, *hr;
    long long i;
    for (i = 0; args && i < args->len; i++)
        perl_array_push(hs, args->elems[i]);
    hr = perl_ref_array(hs);
    perl_hash_set_str(h, "h", hr); perl_free(hr);
    obj = perl_ref_hash(h);
    if (obj->blessed_class) free(obj->blessed_class);
    obj->blessed_class = strdup("IO::Select");
    return obj;
}

/* Case-insensitive helpers for emulating the encoding::euc* heuristics. */
static int nst_ci_equals(const char *a, const char *b) {
    return (a && b) ? (strcasecmp(a, b) == 0) : 0;
}
static int nst_ci_start_with(const char *s, const char *p) {
    return (s && p) && strncasecmp(s, p, strlen(p)) == 0;
}
static int nst_ci_end_with(const char *s, const char *p) {
    if (!s || !p) return 0;
    size_t sl = strlen(s), pl = strlen(p);
    return pl <= sl && strncasecmp(s + sl - pl, p, pl) == 0;
}

/* encoding::_get_locale_encoding — emulate the POSIX::setlocale() fallback
   path of Perl's encoding.pm.  The MSWin32 path and the I18N::Langinfo path
   are intentionally skipped here (Langinfo "isn't available everywhere");
   that matches real Perl, which falls through to the POSIX::setlocale()
   block.  Real Perl (encoding.pm):
       my $locale = POSIX::setlocale(POSIX::LC_CTYPE());   // LC_CTYPE() == 0
       if ($locale =~ /^([^\.]+)\.([^\.@]+)(?:@.*)?$/) {
           my ($country_language, $locale_encoding) = ($1, $2);
           if (lc($locale_encoding) eq 'euc') {
               ja_JP -> euc-jp, ko_KR -> euc-kr, zh_CN -> euc-cn,
               zh_TW -> euc-tw ; else Carp::croak(...)
           }
       }
       return $locale_encoding;   // undef for "C"/"POSIX" and other non-matches
   We replicate the regex as a simple byte scan (first '.', then the run of
   bytes that are neither '.' nor '@') and return the same encoding name
   string, or undef.  The ambiguous-EUC carp is swallowed by the caller's
   eval in practice, so we simply return undef there. */
static PerlValue *nst_encoding_get_locale_encoding(PerlArray *args) {
    PerlValue *ret = perl_alloc_undef();
    const char *loc = NULL;

    PerlValue *cat_pv = perl_alloc_int(0);           /* POSIX::LC_CTYPE() == 0 */
    PerlValue *loc_pv = perl_posix_setlocale(cat_pv, NULL);
    perl_free(cat_pv);
    if (loc_pv && loc_pv->tag == PERL_UNDEF) { perl_free(loc_pv); return ret; }
    if (loc_pv) { loc = perl_to_string_dup(loc_pv); perl_free(loc_pv); }
    if (!loc) return ret;

    /* regex: /^([^.]+)\.([^.@]+)(?:@.*)?$/  — a '.' starts the locale, the
       encoding field is the run of bytes after it that are neither '.' nor
       '@'; the optional @suffix then requires end-of-string or an '@'.  A
       trailing '.' after the field means no match. */
    const char *dot = strchr(loc, '.');
    if (!dot) return ret;
    const char *enc_start = dot + 1;
    const char *p = enc_start;
    while (*p && *p != '.' && *p != '@') p++;
    if (*p == '.' || (*p != '\0' && *p != '@')) return ret;   /* no match */
    {
        size_t country_len = (size_t)(dot - loc);
        size_t enc_len = (size_t)(p - enc_start);
        /* country = loc[0, country_len); encoding = enc_start[0, enc_len) */
        char *cl = (char *)malloc(country_len + 1);
        char *le = (char *)malloc(enc_len + 1);
        if (cl && le) {
            memcpy(cl, loc, country_len);        cl[country_len] = '\0';
            memcpy(le, enc_start, enc_len);      le[enc_len] = '\0';
            if (strcasecmp(le, "euc") == 0) {
                if (nst_ci_start_with(cl, "ja_JP") || nst_ci_end_with(cl, "japan") ||
                    nst_ci_end_with(cl, "japanese")) {
                    ret = perl_alloc_string("euc-jp");
                } else if (nst_ci_start_with(cl, "ko_KR") ||
                             nst_ci_equals(cl, "korea") ||
                             nst_ci_equals(cl, "korean")) {
                    ret = perl_alloc_string("euc-kr");
                } else if (nst_ci_start_with(cl, "zh_CN") ||
                             nst_ci_end_with(cl, "chin") ||
                             nst_ci_equals(cl, "china") ||
                             nst_ci_equals(cl, "chinese")) {
                    ret = perl_alloc_string("euc-cn");
                } else if (nst_ci_start_with(cl, "zh_TW") ||
                             nst_ci_equals(cl, "taiwan") ||
                             nst_ci_equals(cl, "taiwanese")) {
                    ret = perl_alloc_string("euc-tw");
                }
                /* else: ambiguous EUC -> real Perl carp's (caught by
                   caller's eval); return undef. */
            } else {
                ret = perl_alloc_string(le);      /* verbatim encoding name */
            }
        }
        free(cl); free(le);
    }
    free((void *)loc);
    return ret;
}

PerlValue *perl_stdlib_method(PerlValue *obj, const char *method, PerlArray *args) {
    const char *cls = NULL;
    if (!method) return NULL;
    if (obj && obj->tag == PERL_STRING && obj->sval) cls = obj->sval;
    else if (obj && obj->blessed_class) cls = obj->blessed_class;

    if (cls && strcmp(cls, "CGI") == 0) {
        if (obj && obj->tag == PERL_STRING && strcmp(method, "new") == 0)
            return perl_cgi_new(args);
        return nst_cgi_method(obj && obj->tag == PERL_STRING ? s_cgi_default : obj, method, args);
    }
    if (cls && (strcmp(cls, "Term::ReadLine") == 0 ||
                strcmp(cls, "Term::ReadLine::Stub") == 0 ||
                strcmp(cls, "Term::ReadLine::Gnu") == 0)) {
        /* D202: wire up Term::ReadLine @ISA = ('Term::ReadLine::Stub') so
           isa() checks work — the module is skipped at compile time so the
           @ISA declaration never runs; set it up here on first access. */
        static int isa_done = 0;
        if (!isa_done) { perl_set_isa("Term::ReadLine", "Term::ReadLine::Stub"); isa_done = 1; }
        if (obj && obj->tag == PERL_STRING && strcmp(method, "new") == 0)
            return nst_readline_new(args);
        if (strcmp(method, "ReadLine") == 0)
            return perl_alloc_string("Term::ReadLine::Stub");
        if (strcmp(method, "readline") == 0) {
            {
                PerlValue *pr = args && args->len ? args->elems[0] : NULL;
                char *ps = pr ? perl_to_string_dup(pr) : strdup("");
                /* Term::ReadLine::Stub::ornaments(1) resolves the termcap
                   capabilities us,ue,md,me and perl prints, on STDERR:
                       us <prompt> ue md  ... (read) ... me
                   i.e. underline-start <prompt> underline-end bold-on, then
                   a bold-off after the read.  With TERM=dumb or an unset
                   TERM these capability strings are empty, so real perl
                   emits only the prompt.  We mirror perl for the xterm-family
                   defaults (us=\e[4m ue=\e[24m md=\e[1m me=\e[0m\e[0m) -- the
                   sequences perl's terminfo resolves for xterm, screen and
                   xterm-256color. */
                const char *term = getenv("TERM");
                int fancy = term && term[0] && strcmp(term, "dumb") != 0;
                const char *us = "\033[4m";          /* smul */
                const char *ue = "\033[24m";         /* rmul */
                const char *md = "\033[1m";          /* bold on (md) */
                const char *me = "\033[0m\033[0m";   /* bold off (me) */
                char buf[4200];
                if (fancy) fprintf(stderr, "%s%s%s%s", us, ps, ue, md);
                else       fputs(ps, stderr);
                fflush(stderr);
                free(ps);
                if (!isatty(0)) { if (fancy) fputs(me, stderr); fflush(stderr); return perl_alloc_undef(); }
                if (!fgets(buf, sizeof buf, stdin)) { if (fancy) fputs(me, stderr); fflush(stderr); return perl_alloc_undef(); }
                {
                    size_t n = strlen(buf);
                    if (n && buf[n-1] == '\n') buf[--n] = 0;
                    if (n && buf[n-1] == '\r') buf[--n] = 0;
                    if (fancy) fputs(me, stderr);
                    fflush(stderr);
                    return perl_alloc_string_len(buf, (long long)n);
                }
            }
        }
        if (strcmp(method, "addhistory") == 0) return perl_alloc_int(0);
        if (strcmp(method, "IN") == 0) return perl_get_stdin();
        if (strcmp(method, "OUT") == 0) return perl_get_stdout();
        if (strcmp(method, "MinLine") == 0) return perl_alloc_int(1);
        if (strcmp(method, "Attribs") == 0) {
            PerlHash *h = perl_anon_hash_new();
            return perl_ref_hash(h);
        }
        return NULL;
    }
    if (cls && strcmp(cls, "IO::Select") == 0) {
        if (obj && obj->tag == PERL_STRING && strcmp(method, "new") == 0)
            return nst_select_new(args);
        {
            PerlValue *hv = nst_hget(obj, "h");
            PerlArray *hs = NULL;
            if (hv && hv->tag == PERL_REF_ARRAY) hs = (PerlArray *)hv->pval;
            perl_free(hv);
            if (strcmp(method, "add") == 0) {
                long long i;
                for (i = 0; args && i < args->len; i++)
                    if (hs) perl_array_push(hs, args->elems[i]);
                return perl_alloc_int(1);
            }
            if (strcmp(method, "remove") == 0) {
                /* #11: drop the handles (matched by descriptor) and return
                   the count removed — returning obj itself let a void-context
                   call free the object */
                long long removed = 0, i, j;
                for (i = 0; args && hs && i < args->len; i++) {
                    FILE *want = nst_fp(args->elems[i]);
                    int wfd = want ? fileno(want) : -1;
                    for (j = 0; j < hs->len; j++) {
                        FILE *fp = nst_fp(hs->elems[j]);
                        if (fp && wfd >= 0 && fileno(fp) == wfd) {
                            PerlValue *gone = hs->elems[j];
                            memmove(hs->elems + j, hs->elems + j + 1,
                                    (size_t)(hs->len - j - 1) * sizeof(PerlValue *));
                            hs->len--;
                            perl_free(gone);
                            removed++;
                            break;
                        }
                    }
                }
                return perl_alloc_int(removed);
            }
            if (strcmp(method, "count") == 0)
                return perl_alloc_int(hs ? hs->len : 0);
            if (strcmp(method, "handles") == 0)
                return perl_array_to_list_return(hs ? nst_list_copy(hs) : perl_anon_array_new());
            if (strcmp(method, "can_read") == 0 || strcmp(method, "can_write") == 0 ||
                strcmp(method, "can_error") == 0) {
                fd_set fds;
                int maxfd = -1;
                long long i;
                struct timeval tv, *tvp = NULL;
                PerlArray *ready = perl_anon_array_new();
                /* #11: no handles is an empty list at once (select with no
                   descriptors and no timeout would block forever) */
                if (!hs || hs->len == 0) return perl_array_to_list_return(ready);
                FD_ZERO(&fds);
                for (i = 0; hs && i < hs->len; i++) {
                    FILE *fp = nst_fp(hs->elems[i]);
                    int fd = fp ? fileno(fp) : -1;
                    if (fd >= 0) { FD_SET(fd, &fds); if (fd > maxfd) maxfd = fd; }
                }
                if (args && args->len) {
                    double t = perl_to_float(args->elems[0]);
                    tv.tv_sec = (long)t;
                    tv.tv_usec = (long)((t - (double)tv.tv_sec) * 1e6);
                    tvp = &tv;
                }
                {
                    int w = 0;
                    if (strcmp(method, "can_read") == 0)
                        w = select(maxfd + 1, &fds, NULL, NULL, tvp);
                    else if (strcmp(method, "can_write") == 0)
                        w = select(maxfd + 1, NULL, &fds, NULL, tvp);
                    else
                        w = select(maxfd + 1, NULL, NULL, &fds, tvp);
                    (void)w;
                }
                for (i = 0; hs && i < hs->len; i++) {
                    FILE *fp = nst_fp(hs->elems[i]);
                    int fd = fp ? fileno(fp) : -1;
                    if (fd >= 0 && FD_ISSET(fd, &fds))
                        perl_array_push(ready, hs->elems[i]);
                }
                return perl_array_to_list_return(ready);
            }
        }
        return NULL;
    }
    if (cls && strcmp(cls, "SelectSaver") == 0) {
        if (strcmp(method, "new") == 0) {
            PerlValue *fh = args && args->len ? args->elems[0] : NULL;
            PerlValue *old = perl_select_fh(fh);
            PerlHash *h = perl_anon_hash_new();
            PerlValue *obj2;
            perl_hash_set_str(h, "old", old);
            perl_free(old);
            obj2 = perl_ref_hash(h);
            if (obj2->blessed_class) free(obj2->blessed_class);
            obj2->blessed_class = strdup("SelectSaver");
            return obj2;
        }
        if (strcmp(method, "DESTROY") == 0) {
            PerlValue *old = nst_hget(obj, "old");
            if (old) { perl_select_fh(old); perl_free(old); }
            return perl_alloc_undef();
        }
        return NULL;
    }
    if (cls && strcmp(cls, "IO::Pipe") == 0) {
        if (obj && obj->tag == PERL_STRING && strcmp(method, "new") == 0)
            return nst_pipe_new();
        if (strcmp(method, "reader") == 0) return nst_hget(obj, "r");
        if (strcmp(method, "writer") == 0) return nst_hget(obj, "w");
        return NULL;
    }
    /* encoding::_get_locale_encoding(): emulate Perl's encoding.pm POSIX::
       setlocale() fallback (see nst_encoding_get_locale_encoding). */
    if (cls && strcmp(cls, "encoding") == 0 &&
        strcmp(method, "_get_locale_encoding") == 0) {
        return nst_encoding_get_locale_encoding(args);
    }
    /* MIME::QuotedPrint functional form (encode_qp/decode_qp are @EXPORT). */
    if (cls && strcmp(cls, "MIME::QuotedPrint") == 0) {
        if (strcmp(method, "encode_qp") == 0) {
            PerlValue *d = args && args->len > 0 ? args->elems[0] : NULL;
            PerlValue *e = args && args->len > 1 ? args->elems[1] : NULL;
            return perl_encode_qp(d, e);
        }
        if (strcmp(method, "decode_qp") == 0) {
            PerlValue *d = args && args->len > 0 ? args->elems[0] : NULL;
            return perl_decode_qp(d);
        }
        return NULL;
    }
    /* Text::Tabs functional form (expand/unexpand are @EXPORT). */
    if (cls && strcmp(cls, "Text::Tabs") == 0) {
        if (strcmp(method, "expand") == 0)
            return perl_tabs_expand(args);
        if (strcmp(method, "unexpand") == 0)
            return perl_tabs_unexpand(args);
        return NULL;
    }
    /* IO::Seekable SEEK_* constants (@EXPORT'd barewords). */
    if (cls && strcmp(cls, "IO::Seekable") == 0) {
        if (strcmp(method, "SEEK_SET") == 0) return perl_alloc_int(SEEK_SET);
        if (strcmp(method, "SEEK_CUR") == 0) return perl_alloc_int(SEEK_CUR);
        if (strcmp(method, "SEEK_END") == 0) return perl_alloc_int(SEEK_END);
        return NULL;
    }
    return NULL;
}





/* ── Mojo::Util ──────────────────────────────────────────────────────────
   Deterministic, self-contained utility functions. Dispatched through
   perl_util_call(name, args) from codegen.cpp's native-module switch,
   which only fires for `use Mojo::Util`-imported names (gated on
   nativeDefined_) or fully-qualified `Mojo::Util::name` calls. */

/* Copy a PerlValue into a fresh NUL-terminated buffer (never NULL; "" for
   undef/empty). Caller always frees. */
static char *util_dup_s(PerlValue *v, long long *len) {
    char *s = perl_to_string_dup_len(v, len);
    if (!s) { s = (char *)malloc(1); if (len) *len = 0; return s; }
    return s;
}

/* Perl's default numeric stringify (matches perl_format_float's integer
   shortcut within 1e15). */
static void util_num_str(double d, char *buf, size_t bufsz) {
    if (isnan(d)) { snprintf(buf, bufsz, "NaN"); return; }
    if (isinf(d)) { snprintf(buf, bufsz, d < 0 ? "-Inf" : "Inf"); return; }
    if (d == (long long)d && fabs(d) < 1e15) {
        snprintf(buf, bufsz, "%lld", (long long)d);
        return;
    }
    snprintf(buf, bufsz, "%.15g", d);
}

static PerlValue *util_trim_pv(PerlValue *v) {
    long long n = 0;
    char *s = util_dup_s(v, &n);
    long long i = 0, j = n;
    while (i < j && isspace((unsigned char)s[i])) i++;
    while (j > i && isspace((unsigned char)s[j - 1])) j--;
    PerlValue *r = perl_alloc_string_len(s + i, j - i);
    free(s);
    return r;
}

static PerlValue *util_unindent_pv(PerlValue *v) {
    long long n = 0;
    char *s = util_dup_s(v, &n);
    char *src = s;
    long long len = n;
    /* Compute perl's min leading [ \t] run: split /\n/ drops trailing empty
       fields; a line with 0 leading ws contributes nothing (excluded). */
    long long cap = (len / 2) + 4;
    long long *starts = malloc((size_t)cap * sizeof(long long));
    long long *lens = malloc((size_t)cap * sizeof(long long));
    long long nlines = 0, p = 0, e;
    while (1) {
        e = p;
        while (e < len && src[e] != '\n') e++;
        if (nlines + 2 > cap) {
            cap *= 2;
            starts = realloc(starts, (size_t)cap * sizeof(long long));
            lens = realloc(lens, (size_t)cap * sizeof(long long));
        }
        starts[nlines] = p; lens[nlines] = e - p; nlines++;
        if (e >= len) break;
        p = e + 1;
    }
    while (nlines > 0 && lens[nlines - 1] == 0) nlines--;
    long long min = -1;
    for (long long k = 0; k < nlines; k++) {
        if (lens[k] == 0) continue;                 /* contributes nothing */
        long long ws = 0;
        while (ws < lens[k] && (src[starts[k] + ws] == ' ' ||
                                src[starts[k] + ws] == '\t')) ws++;
        if (ws == 0) continue;                        /* perl: length $1||() */
        if (min < 0 || ws < min) min = ws;
    }
    if (min < 0) {                                 /* all-empty / empty input */
        free(starts); free(lens);
        PerlValue *r = perl_alloc_string_len(src, len);
        if (s) free(s);
        return r;
    }
    /* Apply s/^[ \t]{0,min}//gm to the ORIGINAL bytes: at each line start
       strip up to `min` leading [ \t], leaving newlines/other bytes intact
       (this preserves a trailing newline, which a split+rejoin would lose). */
    size_t need = (size_t)len + 1;
    char *out = malloc(need);
    size_t o = 0;
    long long i = 0;
    int at_start = 1;
    while (i < len) {
        if (at_start) {
            long long ws = 0;
            while (i + ws < len && ws < min &&
                   (src[i + ws] == ' ' || src[i + ws] == '\t')) ws++;
            i += ws;
            at_start = 0;
            continue;
        }
        if (src[i] == '\n') { out[o++] = src[i++]; at_start = 1; continue; }
        out[o++] = src[i++];
    }
    out[o] = '\0';
    PerlValue *r = perl_alloc_string_len(out, (long long)o);
    free(starts); free(lens); free(out);
    if (s) free(s);
    return r;
}

static PerlValue *util_quote_pv(PerlValue *v) {
    long long n = 0;
    char *s = util_dup_s(v, &n);
    /* Worst case every input char is '"' or '\\' and needs a doubled
       backslash, so the content is at most 2*n bytes; plus the two
       surrounding quotes and the NUL terminator.  The old "(n+3)" only
       allowed a single escape and wrote the terminator (and sometimes the
       escaped char) one past the buffer — a heap-buffer-overflow. */
    size_t need = (size_t)n * 2 + 3;
    char *out = malloc(need);
    size_t o = 0;
    out[o++] = '"';
    for (long long i = 0; i < n; i++) {
        char c = s[i];
        if (c == '"' || c == '\\') out[o++] = '\\';
        out[o++] = c;
    }
    out[o++] = '"';
    out[o] = '\0';
    PerlValue *r = perl_alloc_string_len(out, (long long)o);
    free(out);
    if (s) free(s);
    return r;
}

static PerlValue *util_unquote_pv(PerlValue *v) {
    long long n = 0;
    char *s = util_dup_s(v, &n);
    if (n < 2 || s[0] != '"' || s[n - 1] != '"') {
        PerlValue *r = perl_alloc_string_len(s, n);
        if (s) free(s);
        return r;
    }
    /* Strip surrounding quotes, then: \\ -> \  and  \" -> " */
    char *mid = s + 1;
    long long m = n - 2;
    size_t need = (size_t)m + 1;
    char *out = malloc(need);
    size_t o = 0;
    long long i = 0;
    while (i < m) {
        if (mid[i] == '\\' && i + 1 < m) {
            char nx = mid[i + 1];
            if (nx == '\\' || nx == '"') { out[o++] = nx; i += 2; continue; }
        }
        out[o++] = mid[i]; i++;
    }
    out[o] = '\0';
    PerlValue *r = perl_alloc_string_len(out, (long long)o);
    free(out);
    if (s) free(s);
    return r;
}

/* camelCase / :: conversion. */
static PerlValue *util_camelize_pv(PerlValue *v) {
    long long n = 0;
    char *s = util_dup_s(v, &n);
    if (n == 0) { if (s) free(s); return perl_alloc_string_len("", 0); }
    if (s[0] >= 'A' && s[0] <= 'Z') {            /* /^[A-Z]/ -> as-is */
        PerlValue *r = perl_alloc_string_len(s, n);
        free(s); return r;
    }
    /* Split on '-' (top), each on '_' (inner); drop trailing empties like
       perl's split; ucfirst<lc> each inner subword, join '' then '::'. */
    long long cap = 8, wc = 0, wstart = 0, i = 0;
    long long *ws = malloc(cap * sizeof(long long));
    long long *we = malloc(cap * sizeof(long long));
    while (i <= n) {
        if (i == n || s[i] == '-') {
            if (wc + 1 > cap) { cap *= 2; ws = realloc(ws, cap * sizeof(long long)); we = realloc(we, cap * sizeof(long long)); }
            ws[wc] = wstart; we[wc] = i; wc++;
            if (i == n) break;
            wstart = i + 1;
        }
        i++;
    }
    while (wc > 0 && (we[wc - 1] - ws[wc - 1]) == 0) wc--;   /* drop trailing empties */
    size_t need = (size_t)n * 2 + 4;
    char *out = malloc(need);
    size_t o = 0;
    for (long long w = 0; w < wc; w++) {
        if (w) { out[o++] = ':'; out[o++] = ':'; }
        long long scap = 8, sc = 0, p = ws[w], ps0 = ws[w];
        long long *ps = malloc(scap * sizeof(long long));
        long long *pe = malloc(scap * sizeof(long long));
        while (p <= we[w]) {
            if (p == we[w] || s[p] == '_') {
                if (sc + 1 > scap) { scap *= 2; ps = realloc(ps, scap * sizeof(long long)); pe = realloc(pe, scap * sizeof(long long)); }
                ps[sc] = ps0; pe[sc] = p; sc++;
                if (p == we[w]) break;
                ps0 = p + 1;
            }
            p++;
        }
        while (sc > 0 && (pe[sc - 1] - ps[sc - 1]) == 0) sc--;
        for (long long k = 0; k < sc; k++) {
            long long st = ps[k];
            if (st < pe[k]) {
                char c = s[st];
                c = (c >= 'A' && c <= 'Z') ? (char)(c + 'a' - 'A') : c;   /* lc */
                c = (c >= 'a' && c <= 'z') ? (char)(c + 'A' - 'a') : c;   /* ucfirst */
                out[o++] = c;
                for (long long x = st + 1; x < pe[k]; x++) {
                    char d = s[x];
                    d = (d >= 'A' && d <= 'Z') ? (char)(d + 'a' - 'A') : d;
                    out[o++] = d;
                }
            }
        }
        free(ps); free(pe);
    }
    out[o] = '\0';
    PerlValue *r = perl_alloc_string_len(out, (long long)o);
    free(ws); free(we); free(out);
    if (s) free(s);
    return r;
}

/* decode: run a line through Perl. Not used here. */

/* Snake_case / '-' split. */
static PerlValue *util_decamelize_pv(PerlValue *v) {
    long long n = 0;
    char *s = util_dup_s(v, &n);
    if (n == 0 || !(s[0] >= 'A' && s[0] <= 'Z')) {  /* !/^[A-Z]/ -> as-is */
        PerlValue *r = perl_alloc_string_len(s, n);
        free(s); return r;
    }
    /* Perl: join '-', map { join('_', lc grep length split /([A-Z]{1}[^A-Z]*)/) }
       split /::/, $str. Each class part split into uppercase-led runs (perl's
       split captures each run; a leading non-uppercase run is included too),
       runs joined with '_', parts joined with '-'. Empty runs dropped. */
    size_t need = (size_t)n * 2 + 4;
    char *out = malloc(need);
    size_t o = 0;
    int first_part = 1;
    long long i = 0;
    while (i < n) {
        /* separate on '::' */
        if (i + 1 < n && s[i] == ':' && s[i + 1] == ':') { i += 2; continue; }
        long long pend = i;
        while (pend < n && !(s[pend] == ':' && pend + 1 < n && s[pend + 1] == ':')) pend++;
        /* part is [i, pend) */
        if (!first_part) out[o++] = '-';
        first_part = 0;
        int first_run = 1;
        long long r = i;
        while (r < pend) {
            long long e = r + 1;
            while (e < pend && !(s[e] >= 'A' && s[e] <= 'Z')) e++;
            /* run is [r, e) */
            if (!first_run) out[o++] = '_';
            first_run = 0;
            for (long long k = r; k < e; k++) {
                char c = s[k];
                if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
                out[o++] = c;
            }
            r = e;
        }
        i = pend;
    }
    out[o] = '\0';
    PerlValue *res = perl_alloc_string_len(out, (long long)o);
    free(out);
    if (s) free(s);
    return res;
}

static PerlValue *util_slugify_pv(PerlValue *v, PerlValue *allow) {
    long long n = 0;
    char *s = util_dup_s(v, &n);
    /* allow_unicode path needs Unicode::Normalize (NFKD/NFKC) -> unavailable.
       For ASCII input the normalization is a no-op, so replicate the ASCII
       result; for non-ASCII with allow truthy we fall through to the ASCII
       removal (best-effort, matches ASCII inputs). */
    char *val = s;
    long long len = n;
    /* remove [^a-zA-Z0-9_\p{PosixSpace}-]+ -> drop bytes that are not
       alphanumeric, underscore, ASCII whitespace, or '-'. */
    size_t need = (size_t)len + 1;
    char *mid = malloc(need);
    size_t o = 0;
    for (long long i = 0; i < len; i++) {
        char c = val[i];
        int keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '_' || c == '-' ||
                   (c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
                    c == '\f' || c == '\v');
        if (keep) mid[o++] = c;
    }
    mid[o] = '\0';
    /* lc + trim + collapse [-\s]+ to '-' */
    for (o = 0; mid[o]; o++) if (mid[o] >= 'A' && mid[o] <= 'Z') mid[o] += 'a' - 'A';
    long long st = 0; while (st < (long long)o && (mid[st]==' '||mid[st]=='\t'||mid[st]=='\n'||mid[st]=='\r'||mid[st]=='\f'||mid[st]=='\v')) st++;
    long long en = (long long)o; while (en > st && (mid[en-1]==' '||mid[en-1]=='\t'||mid[en-1]=='\n'||mid[en-1]=='\r'||mid[en-1]=='\f'||mid[en-1]=='\v')) en--;
    char *out = malloc((size_t)(en - st) + 2);
    size_t oo = 0;
    int prev_dash = 0;
    for (long long i = st; i < en; i++) {
        char c = mid[i];
        if (c==' '||c=='\t'||c=='\n'||c=='\r'||c=='\f'||c=='\v') {
            if (!prev_dash && oo > 0) { out[oo++] = '-'; prev_dash = 1; }
        } else { out[oo++] = c; prev_dash = 0; }
    }
    out[oo] = '\0';
    PerlValue *r = perl_alloc_string_len(out, (long long)oo);
    free(out); free(mid);
    if (s) free(s);
    return r;
}

static PerlValue *util_xml_pv(PerlValue *v) {
    long long n = 0;
    char *s = util_dup_s(v, &n);
    size_t need = (size_t)n * 6 + 1;
    char *out = malloc(need);
    size_t o = 0;
    for (long long i = 0; i < n; i++) {
        char c = s[i];
        switch (c) {
            case '&': out[o++]='&';out[o++]='a';out[o++]='m';out[o++]='p';out[o++]=';'; break;
            case '<': out[o++]='&';out[o++]='l';out[o++]='t';out[o++]=';'; break;
            case '>': out[o++]='&';out[o++]='g';out[o++]='t';out[o++]=';'; break;
            case '"': out[o++]='&';out[o++]='q';out[o++]='u';out[o++]='o';out[o++]='t';out[o++]=';'; break;
            case '\'': out[o++]='&';out[o++]='#';out[o++]='3';out[o++]='9';out[o++]=';'; break;
            default: out[o++] = c;
        }
    }
    out[o] = '\0';
    PerlValue *r = perl_alloc_string_len(out, (long long)o);
    free(out);
    if (s) free(s);
    return r;
}

static PerlValue *util_url_esc_pv(PerlValue *v, PerlValue *pattern) {
    long long n = 0;
    char *s = util_dup_s(v, &n);
    int has_pat = (pattern != NULL && pattern->tag != PERL_UNDEF &&
                   strlen(perl_to_string(pattern)) > 0);
    size_t need = (size_t)n * 3 + 1;
    char *out = malloc(need);
    size_t o = 0;
    if (!has_pat) {
        for (long long i = 0; i < n; i++) {
            char c = s[i];
            int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                     (c >= '0' && c <= '9') || c=='-'||c=='.'||c=='_'||c=='~';
            if (ok) { out[o++] = c; }
            else { char h[4]; snprintf(h, sizeof h, "%%%02X", (unsigned char)c);
                   out[o++] = h[0]; out[o++] = h[1]; out[o++] = h[2]; }
        }
    } else {
        /* Pattern path: default-ish negated char class. Compile the pattern's
           negation via a simple scan is unsafe for arbitrary regexes; fall
           back to the default safe set for a literal pattern. */
        for (long long i = 0; i < n; i++) {
            char c = s[i];
            int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                     (c >= '0' && c <= '9') || c=='-'||c=='.'||c=='_'||c=='~';
            if (ok) { out[o++] = c; }
            else { char h[4]; snprintf(h, sizeof h, "%%%02X", (unsigned char)c);
                   out[o++] = h[0]; out[o++] = h[1]; out[o++] = h[2]; }
        }
    }
    out[o] = '\0';
    PerlValue *r = perl_alloc_string_len(out, (long long)o);
    free(out);
    if (s) free(s);
    return r;
}

static PerlValue *util_url_unesc_pv(PerlValue *v) {
    long long n = 0;
    char *s = util_dup_s(v, &n);
    size_t need = (size_t)n + 1;
    char *out = malloc(need);
    size_t o = 0;
    for (long long i = 0; i < n; i++) {
        if (s[i] == '%' && i + 2 < n) {
            char h1 = s[i+1], h2 = s[i+2];
            int v1 = (h1>='0'&&h1<='9')?h1-'0':((h1>='a'&&h1<='f')?h1-'a'+10:(h1>='A'&&h1<='F')?h1-'A'+10:-1);
            int v2 = (h2>='0'&&h2<='9')?h2-'0':((h2>='a'&&h2<='f')?h2-'a'+10:(h2>='A'&&h2<='F')?h2-'A'+10:-1);
            if (v1>=0 && v2>=0) { out[o++] = (char)(v1*16+v2); i += 2; continue; }
        }
        out[o++] = s[i];
    }
    out[o] = '\0';
    PerlValue *r = perl_alloc_string_len(out, (long long)o);
    free(out);
    if (s) free(s);
    return r;
}

/* Mojo::Util::_round: one decimal place below 10, integer at/above.
   Writes NUL-terminated into buf (buf must hold >= 64). */
static void util_human_round_str(double d, char *buf, size_t buflen) {
    if (d < 10.0) {
        double v = (double)((long long)(d * 10.0 + 0.5)) / 10.0;
        util_num_str(v, buf, buflen);
    } else {
        snprintf(buf, buflen, "%lld", (long long)(d + 0.5));
    }
}

/* --- Mojo::Util punycode (RFC 3492) — faithful port of Mojo::Util ---
   Operates on Perl code points. Input bytes are UTF-8 decoded when the
   value carries PV_FLAG_UTF8 (wide char), otherwise treated as Latin-1
   bytes (== code point, matching perl's split// + ord on a byte string).
   Output follows perl's print rule: if any code point > 255 the whole
   result is UTF-8 encoded (and flagged), otherwise single-byte Latin-1. */

enum {
    PU_BASE = 36, PU_TMIN = 1, PU_TMAX = 26, PU_SKEW = 38,
    PU_DAMP = 700, PU_INITIAL_N = 128, PU_INITIAL_BIAS = 72
};

/* decode one UTF-8 code point starting at *pp (advances *p); returns cp, or -1
   on a short/invalid sequence. `end` bounds the buffer. */
static long long pu_utf8_decode(const unsigned char **pp, const unsigned char *end) {
    const unsigned char *p = *pp;
    long long cp;
    int extra;
    if (p >= end) return -1;
    if (*p < 0x80) { *pp = p + 1; return *p; }
    if ((*p >> 5) == 0x6)      { cp = (unsigned char)*p & 0x1f; extra = 1; }
    else if ((*p >> 4) == 0xE) { cp = (unsigned char)*p & 0x0f; extra = 2; }
    else                       { cp = (unsigned char)*p & 0x07; extra = 3; }
    p++;
    for (int k = 0; k < extra; k++) {
        if (p >= end) break;
        cp = (cp << 6) | ((unsigned char)*p & 0x3f);
        p++;
    }
    *pp = p;
    return cp;
}

/* encode code point cp into buf (>= 4 bytes); returns the byte count. */
static int pu_utf8_encode(unsigned char *buf, long long cp) {
    if (cp < 0x80) { buf[0] = (unsigned char)cp; return 1; }
    if (cp < 0x800) {
        buf[0] = (unsigned char)(0xC0 | (cp >> 6));
        buf[1] = (unsigned char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        buf[0] = (unsigned char)(0xE0 | (cp >> 12));
        buf[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (unsigned char)(0x80 | (cp & 0x3F));
        return 3;
    }
    buf[0] = (unsigned char)(0xF0 | (cp >> 18));
    buf[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
    buf[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
    buf[3] = (unsigned char)(0x80 | (cp & 0x3F));
    return 4;
}

static long long pu_adapt(long long delta, long long numpoints, int firsttime) {
    /* perl 'use integer': all operands are >= 0 here, so C truncation == perl */
    delta = firsttime ? delta / PU_DAMP : delta / 2;
    delta += delta / numpoints;
    long long k = 0;
    while (delta > ((long long)(PU_BASE - PU_TMIN) * PU_TMAX) / 2) {
        delta /= (long long)(PU_BASE - PU_TMIN);
        k += PU_BASE;
    }
    return k + (((long long)(PU_BASE - PU_TMIN + 1) * delta) / (delta + PU_SKEW));
}

/* Growable code-point append. Allocates on first use (arr == NULL). */
#define PU_CP_APPEND(arr, len, cap, cp) \
    do { if ((arr) == NULL || (len) + 1 > (cap)) { if ((cap) == 0) (cap) = 8; (arr) = realloc((arr), (size_t)(cap) * sizeof(long long)); } (arr)[(len)++] = (long long)(cp); } while (0)

static PerlValue *util_puny_decode_pv(PerlValue *v) {
    long long n_in = 0;
    unsigned char *s = (unsigned char *)util_dup_s(v, &n_in);
    long long *out = NULL;
    long long cap = 8, len = 0;
    long long N = PU_INITIAL_N, I = 0, bias = PU_INITIAL_BIAS;
    int wide = 0;

    if (!s || n_in == 0)
        return perl_alloc_string_len("", 0);

    /* basic part: code points of s[0..last_dash) (RFC: split at last '-')
       perlc stores code points <= 255 as single bytes WITHOUT PV_FLAG_UTF8
       (each byte IS the code point); only when the flag is set do we UTF-8
       decode to wide code points. */
    long long dash = -1;
    for (long long i = 0; i < n_in; i++) if (s[i] == 0x2d) dash = i;
    long long enc_start = (dash >= 0) ? dash + 1 : 0;
    int dec_utf8 = (v != NULL) ? ((v->flags & PV_FLAG_UTF8) != 0) : 0;

    if (dash >= 0) {
        if (dec_utf8) {
            const unsigned char *p = s, *pend = s + dash;
            while (p < pend) {
                long long cp = pu_utf8_decode(&p, pend);
                if (cp < 0) break;
                if (cp > 255) wide = 1;
                PU_CP_APPEND(out, len, cap, cp);
            }
        } else {
            for (long long i = 0; i < dash; i++) {
                long long cp = (unsigned char)s[i];
                if (cp > 255) wide = 1;   /* never for a byte, but keep symmetry */
                PU_CP_APPEND(out, len, cap, cp);
            }
        }
    }

    /* decode the encoded suffix */
    long long pos = enc_start;
    while (pos < n_in) {
        long long oldi = I, w = 1, k;
        long long digit;
        for (k = PU_BASE; ; k += PU_BASE) {
            if (pos >= n_in) break;   /* perl: empty substr -> digit 0 -> last */
            long long raw = s[pos++];
            digit = raw < 0x40 ? raw + (26 - 0x30) : ((raw & 0x1f) - 1);
            I += digit * w;
            long long t = k - bias;
            if (t < PU_TMIN) t = PU_TMIN; else if (t > PU_TMAX) t = PU_TMAX;
            if (digit < t) break;
            w *= PU_BASE - t;
        }
        bias = pu_adapt(I - oldi, len + 1, oldi == 0);
        N += I / (len + 1);
        I = I % (len + 1);
        /* splice out, I, 0, chr(N) -> insert at I, then I++ */
        if (I > len) I = len;        /* defensive: never out of range */
        if (out == NULL || len + 1 > cap) { if (cap == 0) cap = 8; cap *= 2; out = realloc(out, (size_t)cap * sizeof(long long)); }
        memmove(&out[I + 1], &out[I], (size_t)(len - I) * sizeof(long long));
        out[I] = N;
        if (N > 255) wide = 1;
        len++;
        I++;
    }

    /* build output string: perl emits UTF-8 if any code point > 255.
       Each wide code point needs up to 4 UTF-8 bytes, so the buffer must
       hold len*4 bytes plus the NUL terminator -- len+4 underflows and
       overflows the heap for wide output (the -O2 crash this fixed). */
    size_t need = (size_t)len * 4 + 4;
    unsigned char *buf = malloc(need);
    size_t o = 0;
    for (long long i = 0; i < len; i++) {
        if (wide) {
            o += pu_utf8_encode(buf + o, out[i]);
        } else {
            buf[o++] = (unsigned char)(out[i] & 0xff);
        }
    }
    buf[o] = '\0';
    PerlValue *r = perl_alloc_string_len((char *)buf, (long long)o);
    if (wide) perl_pv_flag_utf8(r);
    free(buf); free(out); free(s);
    return r;
}

static int pu_cp_cmp(const void *a, const void *b) {
    long long x = *(const long long *)a, y = *(const long long *)b;
    return (x > y) - (x < y);
}

static PerlValue *util_puny_encode_pv(PerlValue *v) {
    long long n_in = 0;
    unsigned char *s = (unsigned char *)util_dup_s(v, &n_in);

    /* iterate input code points. perlc stores code points <= 255 as single
       bytes WITHOUT PV_FLAG_UTF8 (Latin-1), so each byte IS the code point;
       only when the flag is set do we UTF-8 decode to wide code points. */
    long long *input = NULL;
    long long n_in_cp = 0;
    int input_utf8 = (v != NULL) ? ((v->flags & PV_FLAG_UTF8) != 0) : 0;
    if (s && n_in > 0) {
        long long cap = 8;
        if (input_utf8) {
            const unsigned char *p = s, *pend = s + n_in;
            input = malloc((size_t)cap * sizeof(long long));
            while (p < pend) {
                long long cp = pu_utf8_decode(&p, pend);
                if (n_in_cp + 1 > cap) { cap *= 2; input = realloc(input, (size_t)cap * sizeof(long long)); }
                if (cp < 0) cp = 0xff;   /* malformed: substitute */
                input[n_in_cp++] = cp;
            }
        } else {
            input = malloc((size_t)n_in * sizeof(long long));
            for (long long i = 0; i < n_in; i++) input[n_in_cp++] = (unsigned char)s[i];
        }
    }

    long long N = PU_INITIAL_N, delta = 0, bias = PU_INITIAL_BIAS;
    /* build basic (ASCII) part + sorted >=128 code points */
    size_t outcap = (size_t)n_in_cp + 8;
    unsigned char *out = malloc(outcap);
    size_t o = 0;
    long long basic = 0;
    long long *high = malloc((size_t)(n_in_cp ? n_in_cp : 1) * sizeof(long long));
    long long n_high = 0;

    for (long long i = 0; i < n_in_cp; i++) {
        if (input[i] < 0x80) {
            if (o + 1 > outcap) { outcap *= 2; out = realloc(out, outcap); }
            out[o++] = (unsigned char)input[i];
            basic++;
        } else {
            high[n_high++] = input[i];
        }
    }
    if (basic > 0) { if (o + 1 > outcap) { outcap *= 2; out = realloc(out, outcap); } out[o++] = 0x2d; }
    qsort(high, n_high, sizeof(long long), pu_cp_cmp);

    long long h = basic, n = N;
    for (long long hi = 0; hi < n_high; hi++) {
        long long m = high[hi];
        if (m < n) continue;
        delta += (m - n) * (h + 1);
        n = m;
        for (long long ci = 0; ci < n_in_cp; ci++) {
            long long c = input[ci];
            if (c < n) { delta++; }
            else if (c == n) {
                long long q = delta;
                for (long long k = PU_BASE; ; k += PU_BASE) {
                    long long t = k - bias;
                    if (t < PU_TMIN) t = PU_TMIN; else if (t > PU_TMAX) t = PU_TMAX;
                    if (q < t) break;
                    long long oo = t + ((q - t) % (PU_BASE - t));
                    long long ch = oo + (oo < 26 ? 97 : (0x30 - 26));
                    if (o + 1 > outcap) { outcap *= 2; out = realloc(out, outcap); }
                    out[o++] = (unsigned char)ch;
                    q = (q - t) / (PU_BASE - t);
                }
                long long ch = q + (q < 26 ? 97 : (0x30 - 26));
                if (o + 1 > outcap) { outcap *= 2; out = realloc(out, outcap); }
                out[o++] = (unsigned char)ch;
                bias = pu_adapt(delta, h + 1, h == basic);
                delta = 0;
                h++;
            }
        }
        delta++;
        n++;
    }

    PerlValue *r = perl_alloc_string_len((char *)out, (long long)o);
    free(out); free(high); free(input); free(s);
    return r;
}

/* ── Mojo::Util gzip / gunzip — zlib raw deflate (RFC 1952) ──────────────
    Mojo::Util::gzip wraps IO::Compress::Gzip (default level == Z_DEFAULT
    COMPRESSION, OS=03/Unix, XFL=00). perl's gzip body is a *raw* deflate
    stream (no zlib wrapper), reproduced here with deflateInit2's negative
    windowBits. Only the 4-byte mtime (bytes 4-7) is nondeterministic — it
    is the current wall-clock time, exactly as in perl. gzip operates on the
    string's raw bytes (wide input is UTF-8-decoded to bytes, matching perl's
    "" . $str coercion). */
#include <time.h>
#include <zlib.h>

static void util_put_le32(unsigned char *p, uLong v) {
    p[0] = (unsigned char)(v & 0xff);
    p[1] = (unsigned char)((v >> 8) & 0xff);
    p[2] = (unsigned char)((v >> 16) & 0xff);
    p[3] = (unsigned char)((v >> 24) & 0xff);
}

/* deflate-compress in/inlen into a heap buffer (caller frees); NULL on
   failure. `*outlen` receives the compressed byte count. */
static unsigned char *util_raw_deflate(const unsigned char *in, uLong inlen, uLong *outlen) {
    z_stream zs; memset(&zs, 0, sizeof(zs));
    if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        return NULL;
    zs.next_in = (Bytef *)in; zs.avail_in = inlen;
    size_t cap = compressBound(inlen);
    unsigned char *buf = malloc(cap);
    if (!buf) { deflateEnd(&zs); return NULL; }
    zs.next_out = buf; zs.avail_out = cap;
    int r = deflate(&zs, Z_FINISH);
    if (r != Z_STREAM_END) { free(buf); deflateEnd(&zs); return NULL; }
    *outlen = zs.total_out;
    deflateEnd(&zs);
    return buf;
}

static PerlValue *util_gzip_pv(PerlValue *v) {
    long long n = 0;
    char *dup = perl_to_string_dup_len(v, &n);
    unsigned long crc;
    unsigned char *def;
    uLong dlen;
    unsigned char hdr[10];
    unsigned char *out;
    PerlValue *r;
    /* header: magic(2), method(1)=deflate, flags(1)=0, mtime(4 LE), XFL(1)=0, OS(1)=Unix */
    memcpy(hdr, (const unsigned char[]){0x1f, 0x8b, 0x08, 0x00}, 4);
    util_put_le32(hdr + 4, (uLong)time(NULL));
    hdr[8] = 0x00; hdr[9] = 0x03;
    def = util_raw_deflate((const unsigned char *)dup, (uLong)n, &dlen);
    crc = crc32(0L, (const Bytef *)dup, (uLong)n);
    if (!def) { free(dup); return perl_alloc_undef(); }
    out = malloc((size_t)(10 + dlen + 8) + 1);
    memcpy(out, hdr, 10);
    memcpy(out + 10, def, dlen);
    util_put_le32(out + 10 + dlen, crc);                       /* CRC-32 of input */
    util_put_le32(out + 10 + dlen + 4, (uLong)(n & 0xffffffff));/* ISIZE mod 2^32 */
    r = perl_alloc_string_len((char *)out, (long long)(10 + dlen + 8));
    free(out); free(def); free(dup);
    return r;
}

static PerlValue *util_gunzip_pv(PerlValue *v) {
    long long n = 0;
    char *dup = perl_to_string_dup_len(v, &n);
    size_t off;
    z_stream zs;
    unsigned char *buf;
    size_t cap;
    int r;
    uLong total;
    PerlValue *res;
    if (!dup || n < 10) return perl_alloc_undef();
    if ((unsigned char)dup[0] != 0x1f || (unsigned char)dup[1] != 0x8b)
        return perl_alloc_undef();
    if ((unsigned char)dup[2] != 0x08)
        return perl_alloc_undef();
    /* skip any FNAME/FCOMMENT in the header (FLG bits 3/4) */
    off = 10;
    if ((unsigned char)dup[3] & 0x08) {
        while (off < (size_t)n && dup[off] != 0) off++;
        if (off >= (size_t)n) { free(dup); return perl_alloc_undef(); }
        off++;
    }
    if ((unsigned char)dup[3] & 0x10) {
        while (off < (size_t)n && dup[off] != 0) off++;
        if (off >= (size_t)n) { free(dup); return perl_alloc_undef(); }
        off++;
    }
    /* inflate the raw deflate body into a growing buffer. NOTE: after a
       realloc the buffer may move, so zs.next_out is recomputed as
       buf + zs.total_out on every iteration (never reset to buf[0], which
       would overwrite the bytes already decoded); avail_out is the
       remaining headroom. */
    memset(&zs, 0, sizeof(zs));
    if (inflateInit2(&zs, -15) != Z_OK) { free(dup); return perl_alloc_undef(); }
    zs.next_in = (Bytef *)(dup + off); zs.avail_in = (uLong)(n - off);
    cap = 256;
    buf = malloc(cap);
    for (;;) {
        zs.next_out = (Bytef *)buf + zs.total_out;
        zs.avail_out = (uInt)(cap - zs.total_out);
        r = inflate(&zs, Z_NO_FLUSH);
        if (r == Z_STREAM_END) break;
        if (r != Z_OK && r != Z_BUF_ERROR) { free(buf); inflateEnd(&zs); free(dup); return perl_alloc_undef(); }
        cap *= 2;
        buf = realloc(buf, cap);
    }
    total = zs.total_out;
    inflateEnd(&zs);
    res = perl_alloc_string_len((char *)buf, (long long)total);
    free(buf); free(dup);
    return res;
}

static PerlValue *util_humanize_pv(PerlValue *v) {
    double size = perl_to_float(v);
    int neg = (size < 0);
    double sz = fabs(size);
    const char *unit = NULL;
    double roundval;
    /* Reproduce perl's successive "/= 1024; < 1024 ?" checks, _round applied
       at each stage (Mojo::Util::_round). */
    if (sz < 1024.0) {
        unit = "B";
        roundval = sz;
    } else {
        sz /= 1024.0;
        if (sz < 1024.0) { unit = "KiB"; roundval = sz; }
        else {
            sz /= 1024.0;
            if (sz < 1024.0) { unit = "MiB"; roundval = sz; }
            else {
                sz /= 1024.0;
                if (sz < 1024.0) { unit = "GiB"; roundval = sz; }
                else {
                    sz /= 1024.0;
                    unit = "TiB"; roundval = sz;
                }
            }
        }
    }
    char num[64];
    util_human_round_str(roundval, num, sizeof num);
    /* perl: "$prefix${size}B" / "$prefix . _round($size) . 'KiB'" — append the
       unit to the rounded number. */
    size_t need = strlen(num) + strlen(unit) + (neg ? 1 : 0) + 1;
    char *out = malloc(need);
    if (neg) snprintf(out, need, "-%s%s", num, unit);
    else     snprintf(out, need, "%s%s", num, unit);
    PerlValue *r = perl_alloc_string_len(out, (long long)strlen(out));
    free(out);
    return r;
}

static PerlValue *util_secure_pv(PerlValue *one, PerlValue *two) {
    long long l1 = 0, l2 = 0;
    char *s1 = util_dup_s(one, &l1);
    char *s2 = util_dup_s(two, &l2);
    int share = (l1 != l2);
    if (share) free(s2);            /* compare against $one when lengths differ */
    long long lim = l1 < l2 ? l1 : l2;
    long long r = (l1 != l2);       /* perl: $r = length one != length two */
    for (long long i = 0; i < lim; i++)
        r |= share ? 0ULL : ((unsigned char)s1[i] ^ (unsigned char)s2[i]);
    int b = (r == 0);
    free(s1);
    if (!share) free(s2);
    return perl_alloc_bool(b);
}

/* ── Mojo::Util html_unescape / html_attr_unescape ───────────────────────
   Faithful port of Mojo::Util::_html / _entity. Operates on Perl code points:
   the input is UTF-8-decoded when it carries PV_FLAG_UTF8, otherwise each raw
   byte is a Latin-1 code point. The result follows perl's print rule: it is
   UTF-8 flagged iff any output code point exceeds 255, otherwise a single-byte
   Latin-1 string (so a source high byte 0x80-0xFF is one output byte unless a
   wider replacement upgrades the whole result, in which case it is UTF-8'd). */

/* windows-1252 remap for the C1 control range (Mojo::Util %C1). Returns the
   remapped code point, or -1 when $cp is not one of the mapped positions. */
static int c1_remap(int cp) {
    switch (cp) {
        case 0x80: return 0x20AC;  case 0x82: return 0x201A;
        case 0x83: return 0x0192;  case 0x84: return 0x201E;
        case 0x85: return 0x2026;  case 0x86: return 0x2020;
        case 0x87: return 0x2021;  case 0x88: return 0x02C6;
        case 0x89: return 0x2030;  case 0x8A: return 0x0160;
        case 0x8B: return 0x2039;  case 0x8C: return 0x0152;
        case 0x8E: return 0x017D;  case 0x91: return 0x2018;
        case 0x92: return 0x2019;  case 0x93: return 0x201C;
        case 0x94: return 0x201D;  case 0x95: return 0x2022;
        case 0x96: return 0x2013;  case 0x97: return 0x2014;
        case 0x98: return 0x02DC;  case 0x99: return 0x2122;
        case 0x9A: return 0x0161;  case 0x9B: return 0x203A;
        case 0x9C: return 0x0153;  case 0x9E: return 0x017E;
        case 0x9F: return 0x0178;
        default:   return -1;
    }
}

/* Binary search for the exact L-byte key name[0..L-1] in the sorted entity
   table (strcmp order). Returns the entry, or NULL. */
static const PerlcHtmlEntity *ent_find(const char *name, size_t L) {
    int lo = 0, hi = (int)PERLC_HTML_ENTITY_COUNT - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        const char *e = perlc_html_entities[mid].name;
        int c = strncmp(name, e, L);
        if (c == 0) {
            size_t el = strlen(e);
            if (el == L) return &perlc_html_entities[mid];
            if (el < L) lo = mid + 1;   /* entry is a proper prefix -> target later */
            else hi = mid - 1;          /* target is a proper prefix  -> entry later */
        } else if (c < 0) hi = mid - 1; else lo = mid + 1;
    }
    return NULL;
}

/* Append cp to the growable output code-point array (returns the array). */
static long long *cp_push(long long *arr, long long *len, long long *cap, long long cp) {
    if (*len + 1 > *cap) { *cap = *cap ? *cap * 2 : 16; arr = realloc(arr, (size_t)*cap * sizeof(long long)); }
    arr[(*len)++] = cp;
    return arr;
}

/* Mojo::Util::_entity named-character-reference resolution. `name`/`n` are the
   captured $2 ($\w+[;=]?); `attr` is 1 for html_attr_unescape. The replacement
   code points are appended to `out` (growable) and the new tail pointer is
   returned. perl chops one char off the end of $name each iteration, returning
   $ENTITIES{prefix} . reverse($rest) on a match and '&' . reverse($rest)
   (the whole match unchanged) on total failure. */
static long long *named_entity(const char *name, size_t n, int attr,
                               long long *out, long long *olen, long long *ocap) {
    for (long long L = (long long)n; L >= 1; L--) {
        const PerlcHtmlEntity *e = ent_find(name, (size_t)L);
        if (e) {
            int ok;
            if (!attr) {
                ok = 1;
            } else {
                /* perl: $name =~ /;$/ || $last !~ /[A-Za-z0-9=]/. $last is the
                   char just chopped off (name[L]), or the empty string when the
                   full name is checked (L==n) -- which never matches the class. */
                int ends_semi = (name[L - 1] == ';');
                int last_bad = (L < (long long)n) &&
                    ((name[L] >= 'A' && name[L] <= 'Z') ||
                     (name[L] >= 'a' && name[L] <= 'z') ||
                     (name[L] >= '0' && name[L] <= '9') || name[L] == '=');
                ok = ends_semi || !last_bad;
            }
            if (ok) {
                out = cp_push(out, olen, ocap, e->cp1);
                if (e->ncp == 2) out = cp_push(out, olen, ocap, e->cp2);
                /* the suffix name[L..n-1] in original order == reverse($rest) */
                for (long long k = L; k < (long long)n; k++)
                    out = cp_push(out, olen, ocap, (unsigned char)name[k]);
                return out;
            }
        }
    }
    out = cp_push(out, olen, ocap, 0x26);
    for (long long k = 0; k < (long long)n; k++)
        out = cp_push(out, olen, ocap, (unsigned char)name[k]);
    return out;
}

static PerlValue *util_html_unesc_pv(PerlValue *v, int attr) {
    long long n_in = 0;
    unsigned char *s = (unsigned char *)util_dup_s(v, &n_in);
    int dec_utf8 = (v != NULL) ? ((v->flags & PV_FLAG_UTF8) != 0) : 0;

    /* decode the input to a code-point array (UTF-8 when wide, else bytes) */
    long long *cp = NULL, ncp = 0, cap = 0;
    if (s && n_in > 0) {
        if (dec_utf8) {
            const unsigned char *p = s, *pend = s + n_in;
            while (p < pend) {
                const unsigned char *q = p;
                long long c = pu_utf8_decode(&q, pend);
                cp = cp_push(cp, &ncp, &cap, (c < 0) ? 0xFFFD : c);
                p = q;
            }
        } else {
            for (long long i = 0; i < n_in; i++)
                cp = cp_push(cp, &ncp, &cap, (unsigned char)s[i]);
        }
    }

    long long *out = NULL, olen = 0, ocap = 0;
    for (long long i = 0; i < ncp; i++) {
        long long ch = cp[i];
        if (ch != 0x26) { out = cp_push(out, &olen, &ocap, ch); continue; }
        long long newi = i + 1;                 /* default: leave '&' as-is */
        int matched = 0;                        /* did an entity consume it? */
        if (i + 1 < ncp) {
            long long k = i + 2;                 /* first char after '#' position */
            if (cp[i + 1] == 0x23) {             /* numeric: &# ... ; */
                long long val = -1, end = -1;
                if (cp[k] >= '0' && cp[k] <= '9') {
                    long long d = 0, cnt = 0, j = k;
                    while (j < ncp && cnt < 7 && cp[j] >= '0' && cp[j] <= '9') {
                        d = d * 10 + (cp[j] - '0'); j++; cnt++;
                    }
                    if (cnt >= 1 && j < ncp && cp[j] == ';') { val = d; end = j + 1; }
                } else if (cp[k] == 'x') {       /* hex: &#x.. ; */
                    long long d = 0, cnt = 0, j = k + 1;
                    while (j < ncp && cnt < 6) {
                        long long hv;
                        char cj = (char)cp[j];
                        if (cj >= '0' && cj <= '9') hv = cj - '0';
                        else if (cj >= 'a' && cj <= 'f') hv = cj - 'a' + 10;
                        else if (cj >= 'A' && cj <= 'F') hv = cj - 'A' + 10;
                        else break;
                        d = d * 16 + hv; j++; cnt++;
                    }
                    if (cnt >= 1 && j < ncp && cp[j] == ';') { val = d; end = j + 1; }
                }
                if (val >= 0) {
                    long long c = val;
                    if (c == 0 || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
                        c = 0xFFFD;
                    else { int r = c1_remap((int)c); if (r >= 0) c = r; }
                    out = cp_push(out, &olen, &ocap, c);
                    newi = end;
                    matched = 1;
                }
            } else {                             /* named: \w+ ; or = */
                long long j = i + 1;
                while (j < ncp &&
                       ((cp[j] >= 'A' && cp[j] <= 'Z') ||
                        (cp[j] >= 'a' && cp[j] <= 'z') ||
                        (cp[j] >= '0' && cp[j] <= '9') || cp[j] == '_'))
                    j++;
                long long namelen = j - (i + 1);
                long long trail = 0;
                if (j < ncp && (cp[j] == ';' || cp[j] == '=')) trail = 1;
                if (namelen > 0) {
                    char *nb = (char *)malloc((size_t)(namelen + trail) + 1);
                    for (long long t = 0; t < namelen + trail; t++)
                        nb[t] = (char)cp[i + 1 + t];
                    nb[namelen + trail] = '\0';
                    out = named_entity(nb, (size_t)(namelen + trail), attr,
                                       out, &olen, &ocap);
                    free(nb);
                    newi = (i + 1) + namelen + trail;
                    matched = 1;
                }
            }
        }
        if (!matched) {
            /* perl leaves a non-entity '&' literal and advances one */
            out = cp_push(out, &olen, &ocap, 0x26);
            newi = i + 1;
        }
        i = newi - 1;
    }

    /* perl's print rule: UTF-8 flagged iff any output code point > 255. */
    int wide = 0;
    for (long long i = 0; i < olen; i++) if (out[i] > 255) wide = 1;
    size_t need = (size_t)(olen > 0 ? olen : 1) * 4 + 4;
    unsigned char *buf = (unsigned char *)malloc(need);
    size_t o = 0;
    for (long long i = 0; i < olen; i++) {
        long long c = out[i];
        if (wide) {
            if (c < 0x80) buf[o++] = (unsigned char)c;
            else if (c < 0x800) { buf[o++] = (unsigned char)(0xC0 | (c >> 6)); buf[o++] = (unsigned char)(0x80 | (c & 0x3F)); }
            else if (c < 0x10000) { buf[o++] = (unsigned char)(0xE0 | (c >> 12)); buf[o++] = (unsigned char)(0x80 | ((c >> 6) & 0x3F)); buf[o++] = (unsigned char)(0x80 | (c & 0x3F)); }
            else { buf[o++] = (unsigned char)(0xF0 | (c >> 18)); buf[o++] = (unsigned char)(0x80 | ((c >> 12) & 0x3F)); buf[o++] = (unsigned char)(0x80 | ((c >> 6) & 0x3F)); buf[o++] = (unsigned char)(0x80 | (c & 0x3F)); }
        } else {
            buf[o++] = (unsigned char)(c & 0xFF);
        }
    }
    buf[o] = '\0';
    PerlValue *r = perl_alloc_string_len((char *)buf, (long long)o);
    if (wide) perl_pv_flag_utf8(r);
    free(buf); free(out); free(cp); free(s);
    return r;
}

/* perl_util_call(name, args) — Mojo::Util native dispatch. `name` is the
   bare function name (as emitted by codegen for an imported call) or a
   fully-qualified `Mojo::Util::name`; the module qualifier, if any, is
   stripped here. Returns undef for an unknown/unimplemented name. */
PerlValue *perl_util_call(const char *name, PerlArray *args) {
    const char *bare = name ? name : "";
    const char *q = strrchr(bare, ':');
    if (q) bare = q + 1;

    PerlValue *a0 = (args && args->len > 0) ? args->elems[0] : perl_alloc_undef();
    PerlValue *a1 = (args && args->len > 1) ? args->elems[1] : perl_alloc_undef();

    if (strcmp(bare, "trim") == 0)            return util_trim_pv(a0);
    if (strcmp(bare, "unindent") == 0)        return util_unindent_pv(a0);
    if (strcmp(bare, "quote") == 0)           return util_quote_pv(a0);
    if (strcmp(bare, "unquote") == 0)         return util_unquote_pv(a0);
    if (strcmp(bare, "camelize") == 0)        return util_camelize_pv(a0);
    if (strcmp(bare, "decamelize") == 0)      return util_decamelize_pv(a0);
    if (strcmp(bare, "slugify") == 0)         return util_slugify_pv(a0, a1);
    if (strcmp(bare, "xml_escape") == 0)      return util_xml_pv(a0);
    if (strcmp(bare, "url_escape") == 0)      return util_url_esc_pv(a0, a1);
    if (strcmp(bare, "url_unescape") == 0)    return util_url_unesc_pv(a0);
    if (strcmp(bare, "humanize_bytes") == 0)  return util_humanize_pv(a0);
    if (strcmp(bare, "secure_compare") == 0)  return util_secure_pv(a0, a1);
    if (strcmp(bare, "punycode_decode") == 0) return util_puny_decode_pv(a0);
    if (strcmp(bare, "punycode_encode") == 0) return util_puny_encode_pv(a0);
    if (strcmp(bare, "gzip") == 0)            return util_gzip_pv(a0);
    if (strcmp(bare, "gunzip") == 0)          return util_gunzip_pv(a0);
    if (strcmp(bare, "html_unescape") == 0)        return util_html_unesc_pv(a0, 0);
    if (strcmp(bare, "html_attr_unescape") == 0)   return util_html_unesc_pv(a0, 1);
    /* Mojo::Util::encode/decode mirror Encode::encode/decode for the common
       UTF-8 case; delegate to the tested Encode core. */
    if (strcmp(bare, "encode") == 0)          return perl_encode_call("encode", args);
    if (strcmp(bare, "decode") == 0)          return perl_encode_call("decode", args);

    /* Aliases to Digest::SHA / MIME::Base64 / native helpers. */
    if (strcmp(bare, "md5_sum") == 0)         return nst_hex(nst_digest_bytes(EVP_md5(), args));
    if (strcmp(bare, "md5_bytes") == 0)       return nst_digest_bytes(EVP_md5(), args);
    if (strcmp(bare, "sha1_sum") == 0)        return nst_hex(nst_digest_bytes(EVP_sha1(), args));
    if (strcmp(bare, "sha1_bytes") == 0)      return nst_digest_bytes(EVP_sha1(), args);
    if (strcmp(bare, "hmac_sha1_sum") == 0)   return nst_hex(nst_hmac(EVP_sha1(),
            args && args->len > 1 ? args->elems[1] : perl_alloc_undef(),
            args && args->len > 0 ? args->elems[0] : perl_alloc_undef()));

    if (strcmp(bare, "b64_encode") == 0) {
        PerlValue *eol = (args && args->len > 1) ? args->elems[1] : perl_alloc_undef();
        return perl_b64_encode(a0, eol);
    }
    if (strcmp(bare, "b64_decode") == 0)      return perl_b64_decode(a0);

    return perl_alloc_undef();
}
