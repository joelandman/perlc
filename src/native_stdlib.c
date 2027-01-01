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
#include <netinet/tcp.h>   /* D332: TCP_NODELAY */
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
#include <zlib.h>   /* Compress::Raw::Zlib native XS layer (also used by the
                       Mojo::Util gzip section further down; header-guarded) */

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

/* ── Mojo::Util monkey_patch ───────────────────────────────────────────────
   monkey_patch($class, name => $sub, ...) installs each $sub into
   "${class}::${name}" via perl_glob_assign (the latest-wins dyn_sub table +
   method table) — exactly what Mojo::BaseUtil::monkey_patch does in perl.
   Mojo::Util is a native module, so the monkey_patch it re-exports (real
   Mojo::Util imports it from Mojo::BaseUtil) has no inlined body; the
   importMap'd Mojo::Util::monkey_patch call dispatches here. Args arrive as
   one flat list: [class, name1, sub1, name2, sub2, ...]. */
PerlValue *perl_monkey_patch(PerlArray *args) {
    if (!args) return perl_alloc_undef();
    long long n = perl_array_len_i64(args);
    if (n < 1) return perl_alloc_undef();
    PerlValue *classv = perl_array_get(args, 0);
    char *cls = classv ? perl_to_string_dup(classv) : NULL;
    if (!cls) return perl_alloc_undef();
    for (long long i = 1; i + 1 < n; i += 2) {
        PerlValue *namev = perl_array_get(args, i);
        PerlValue *subv  = perl_array_get(args, i + 1);
        char *nm = namev ? perl_to_string_dup(namev) : NULL;
        if (nm) {
            size_t flen = strlen(cls) + 2 + strlen(nm) + 1;
            char *fullname = (char *)malloc(flen);
            if (fullname) {
                snprintf(fullname, flen, "%s::%s", cls, nm);
                perl_glob_assign(fullname, subv);
                free(fullname);
            }
            free(nm);
        }
    }
    free(cls);
    return perl_alloc_undef();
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
#ifdef SO_RCVTIMEO
    C(SO_RCVTIMEO);
#endif
#ifdef SO_SNDTIMEO
    C(SO_SNDTIMEO);
#endif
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
#ifdef TCP_NODELAY
    C(TCP_NODELAY);
#endif
#ifdef TCP_KEEPALIVE
    C(TCP_KEEPALIVE);
#endif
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
    if (!nst_is_io_class(cls) && !(obj && obj->tag == PERL_FILEHANDLE) &&
        !(obj && obj->tag == PERL_REF_SCALAR && !obj->blessed_class && nst_fp(obj)))
        return NULL;

    /* D329: a method call on a glob ref. Real Perl's `\*STDERR` dispatches
       via the glob's shared IO slot (a blessed IO::File), so
       `$globref->print(...)` writes to the handle. perlc represents
       `\*NAME` as a scalar ref wrapping the PERL_FILEHANDLE, so unwrap to
       that handle and let every IO operation below act on the real
       filehandle: the reads already unwrapped (nst_fp / fh_as_handle), but
       close/autoflush/open's in-place rebinding needs the handle itself.
       A blessed ref keeps its class and is left to normal dispatch. */
    if (obj && obj->tag == PERL_REF_SCALAR && !obj->blessed_class && obj->pval) {
        PerlValue *u = obj;
        int depth = 0;
        while (u && u->tag == PERL_REF_SCALAR && u->pval && depth < 4) {
            u = (PerlValue *)u->pval;
            depth++;
        }
        if (u && u->tag == PERL_FILEHANDLE)
            obj = u;
    }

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
        /* perl_printf_fh (the builtin `printf $fh, ...` path): the old
           "print the format raw, then print the args raw" fallback emitted
           `%s=%d\nanswer42` instead of `answer=42\n`. perl_printf_fh takes
           the args EXCLUDING the format (args[0] is the format here), and
           both the builtin and the method return 1. */
        if (args && args->len) {
            PerlArray *rest = perl_array_new();
            long long i;
            for (i = 1; i < args->len; i++) perl_array_push(rest, args->elems[i]);
            perl_printf_fh(obj, args->elems[0], rest);
            perl_array_free(rest);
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
        tmp = malloc((size_t)want + 1);
        /* D331: real Perl's $fh->sysread / $fh->read is sysread(2): one
           read that returns however many bytes are available (short reads
           are normal, 0 at EOF, undef on error) — NOT fread's "fill the
           whole count or block to EOF". fread made every read short of
           the requested count hang: Mojo::IOLoop::Stream's 128 KiB chunk
           reads on an idle pipe never returned, and Prefork's reader
           sysread(4 MiB) never returned either. Matches the function
           form's perl_sysread_fh, which already used read(2). */
        got = read(fileno(fp), tmp, (size_t)want);
        if (got < 0) { free(tmp); return perl_alloc_undef(); }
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

/* ── D375: HTML::Entities — the subs HTML::Parser's XS provides ──────────
   HTML/Entities.pm is inlined (encode_entities, the %entity2char /
   %char2entity tables and Version are pure Perl and work as-is), but
   decode_entities / _decode_entities / UNICODE_SUPPORT are NOT in the
   .pm: its line 159 `require HTML::Parser; # for fast XS implemented
   decode_entities` — HTML::Parser's XS (Parser.so) provides them, and
   perlc does not run XS (real perl: all three exist only after that XS
   loads; UNICODE_SUPPORT returns 1). Implemented natively here, the
   same shape as the Compress::Raw::Zlib dispatch in perl_stdlib_method.

   Semantics matched against real HTML::Entities 3.86 on perl 5.44:
   - decode_entities(STR, ...): each argument decoded independently;
     list context returns the decoded list, scalar context decodes the
     FIRST argument only (extras ignored — verified: not the last).
     `decode` is the alias Entities.pm installs (`*decode = \&
     decode_entities`, line 509) — HTML::HeadParser calls
     HTML::Entities::decode. A bare call after `use HTML::Entities`
     reaches the qualified name through the import alias, so one
     dispatch covers both forms.
   - The trailing ';' of a reference is OPTIONAL and consumed on a
     successful decode (verified: "&lt" -> "<", "&#65" -> "A",
     "&#65x" -> "Ax").
   - Numeric refs &#NNN; / &#xHH; / &#XHH;: codepoints 1..0x10FFFF
     decode (surrogates become U+FFFD); 0 and out-of-range values are
     left verbatim. KNOWN DIVERGENCE: real perl also maps 0x10FFFE /
     0x10FFFF to U+FFFD (its exact rule there is opaque); perlc decodes
     them as valid codepoints — two codepoints at the very top of the
     Unicode range, unreachable in real HTML.
   - Named refs &name: exact case-sensitive %entity2char lookup (the
     module's own 253-entry HTML 4.01 table — verified: HTML5-only
     names like &CenterDot; are left verbatim, unlike Mojo::Util's
     HTML5 set in html_entities.h); the greedy name must be a key
     exactly (&ltX is verbatim even though &lt is known). With
     _decode_entities' $expand_prefix a failed exact match falls back
     to the LONGEST table key that is a prefix of the name (&foobar
     with {fo,foo} -> foo's value + "bar"). A failed match emits the
     '&' and rescans, so the reference text passes through verbatim.
   - The default table is the inlined module's own
     %HTML::Entities::entity2char (glob registry, D110 — the same
     registration a qualified %HTML::Entities::entity2char read uses);
     a program calling the sub without loading the module degrades to
     numeric-only decoding (real perl would have no sub at all).
   - _decode_entities(STR, \%tbl[, $expand]): decodes its first
     argument IN PLACE (the XS modifies the string and returns undef)
     and dies "2nd argument must be hash reference" on a non-hash-ref
     table.
   - The result follows perl's encoding rule (the same model as
     Mojo::Util's html_unescape below): a flagged input keeps its flag
     (the XS propagates it — verified), and any output code point
     > 0xFF makes the result UTF-8 encoded + PV_FLAG_UTF8-flagged,
     promoting every 0x80-0xFF byte to its 2-byte UTF-8 form; an
     unflagged input with no wide output stays a single-byte Latin-1
     string (verified: &#230; alone -> the raw byte e6 unflagged;
     &#230; alongside &#8364; -> c3 a6 flagged). */

/* Code-point array (the same model as Mojo::Util's util_html_unesc_pv
   further down this file): entity decoding operates on perl code
   points — the input is UTF-8 decoded when it carries PV_FLAG_UTF8,
   otherwise each raw byte is a Latin-1 code point — and the result is
   UTF-8 encoded + PV_FLAG_UTF8-flagged iff any output code point
   exceeds 255, otherwise a single-byte Latin-1 string. */

typedef struct { long long *v; long long len, cap; } NstCpArr;

static void nst_cp_push(NstCpArr *a, long long cp) {
    if (a->len + 1 > a->cap) {
        a->cap = a->cap ? a->cap * 2 : 64;
        a->v = (long long *)realloc(a->v, (size_t)a->cap * sizeof *a->v);
    }
    a->v[a->len++] = cp;
}

static long long pu_utf8_decode(const unsigned char **pp, const unsigned char *end);
static int pu_utf8_encode(unsigned char *buf, long long cp);

/* Decode a byte buffer into code points (UTF-8 when flagged, else
   Latin-1 bytes) and append them to `out`. */
static void nst_html_input_cps(NstCpArr *out, const char *s, long long n,
                               int flagged) {
    long long p = 0;
    if (flagged) {
        while (p < n) {
            const unsigned char *q = (const unsigned char *)s + p;
            long long cp = pu_utf8_decode(&q, (const unsigned char *)s + n);
            nst_cp_push(out, cp < 0 ? 0xFFFD : cp);
            p = (long long)(q - (const unsigned char *)s);
        }
    } else {
        for (; p < n; p++)
            nst_cp_push(out, (unsigned char)s[p]);
    }
}

/* Append a table value's code points (UTF-8 when flagged, Latin-1
   bytes otherwise). */
static void nst_html_value_cps(NstCpArr *out, PerlValue *v) {
    if (!v) return;
    long long n = 0;
    char *s = perl_to_string_dup_len(v, &n);
    if (!s) return;
    if (n > 0)
        nst_html_input_cps(out, s, n,
                           (v->tag == PERL_STRING && (v->flags & PV_FLAG_UTF8)));
    free(s);
}

static int nst_html_is_name_cp(long long c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9');
}

static int nst_html_has_wide(const NstCpArr *a) {
    for (long long i = 0; i < a->len; i++)
        if (a->v[i] > 0xFF) return 1;
    return 0;
}

/* Encode the output code points. `wide` (the caller seeds it with the
   input's flag OR-ed with nst_html_has_wide): UTF-8 + PV_FLAG_UTF8 when
   set (perl's promotion rule — a flagged input keeps its flag, the XS
   propagates it), single Latin-1 bytes otherwise. */
static PerlValue *nst_html_encode_cps(const NstCpArr *out, int wide) {
    char *buf = (char *)malloc((size_t)out->len * 4 + 1);
    long long o = 0;
    for (long long i = 0; i < out->len; i++) {
        long long c = out->v[i];
        if (wide) o += pu_utf8_encode((unsigned char *)buf + o, c);
        else buf[o++] = (char)(c & 0xFF);
    }
    buf[o] = '\0';
    PerlValue *r = perl_alloc_string_len(buf, o);
    free(buf);
    if (wide) perl_pv_flag_utf8(r);
    return r;
}

/* The scanner. tbl may be NULL (numeric refs only). The trailing ';' of
   a reference is OPTIONAL and consumed on a successful decode (verified:
   decode_entities("&lt") -> "<", decode_entities("&#65") -> "A",
   decode_entities("&#65x") -> "Ax"); a failed match (unknown name,
   invalid numeric value, no digits) emits the '&' and rescans from the
   next character, so the reference text passes through verbatim. */
static void nst_html_decode_cps(NstCpArr *out, const NstCpArr *in,
                                PerlHash *tbl, int expand) {
    const long long *s = in->v;
    long long len = in->len;
    long long i = 0;
    while (i < len) {
        long long c = s[i];
        if (c != 0x26) { nst_cp_push(out, c); i++; continue; }
        /* numeric character reference: &#NNN / &#xHH / &#XHH; */
        if (i + 2 < len && s[i + 1] == '#') {
            long long j = i + 2;
            int hex = 0;
            if (j < len && (s[j] == 'x' || s[j] == 'X')) { hex = 1; j++; }
            unsigned long val = 0;
            int overflow = 0, ndigit = 0;
            unsigned long base = hex ? 16 : 10;
            while (j < len) {
                long long ch = s[j];
                int d = (ch >= '0' && ch <= '9') ? (int)(ch - '0')
                      : (hex && ch >= 'a' && ch <= 'f') ? (int)(ch - 'a' + 10)
                      : (hex && ch >= 'A' && ch <= 'F') ? (int)(ch - 'A' + 10)
                      : -1;
                if (d < 0) break;
                if (val > (0x7FFFFFFFUL - (unsigned long)d) / base) overflow = 1;
                else val = val * base + (unsigned long)d;
                ndigit++;
                j++;
            }
            if (ndigit > 0) {
                long long k = j;
                if (k < len && s[k] == ';') k++;   /* ';' optional */
                if (!overflow && val >= 1 && val <= 0x10FFFFUL) {
                    long long cp = (long long)val;
                    if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
                    nst_cp_push(out, cp);
                    i = k;
                    continue;
                }
            }
            /* invalid value (0, out of range, overflow): verbatim */
            nst_cp_push(out, c); i++;
            continue;
        }
        /* named character reference: &name[0-9]* (case-sensitive; the
           greedy name must be a table key exactly — &ltX is verbatim
           even though &lt is known) */
        if (i + 1 < len &&
            ((s[i + 1] >= 'a' && s[i + 1] <= 'z') ||
             (s[i + 1] >= 'A' && s[i + 1] <= 'Z'))) {
            long long j = i + 1;
            while (j < len && nst_html_is_name_cp(s[j])) j++;
            long long nlen = j - (i + 1);
            if (tbl) {
                char nm[64];
                int found = 0;
                if (nlen > 0 && nlen < (long long)sizeof nm) {
                    for (long long k = 0; k < nlen; k++)
                        nm[k] = (char)s[i + 1 + k];
                    nm[nlen] = '\0';
                    /* perl_hash_get_str_ref returns the undef sentinel (a
                       non-NULL static) for a MISSING key — check existence
                       first, or every unknown entity would "decode" to
                       nothing instead of staying verbatim */
                    PerlValue *kv = perl_alloc_string_len(nm, nlen);
                    if (perl_hash_exists_sv(tbl, kv)) {
                        found = 1;
                        nst_html_value_cps(out, perl_hash_get_str_ref(tbl, nm));
                        i = j;
                        if (i < len && s[i] == ';') i++;   /* ';' consumed */
                    }
                    perl_free(kv);
                }
                if (found) continue;
                if (expand) {
                    /* longest table key that is a prefix of the name
                       (&foobar with {fo,foo} -> foo's value + "bar") */
                    PerlHashEntry *best = NULL;
                    long long bestlen = 0;
                    for (int bi = 0; bi < PERL_HASH_BUCKETS; bi++)
                        for (PerlHashEntry *e = tbl->buckets[bi]; e; e = e->next) {
                            long long klen = (long long)strlen(e->key);
                            if (klen > bestlen && klen <= nlen) {
                                int m = 1;
                                for (long long k = 0; k < klen; k++)
                                    if ((unsigned char)e->key[k] !=
                                        (unsigned char)s[i + 1 + k]) { m = 0; break; }
                                if (m) { best = e; bestlen = klen; }
                            }
                        }
                    if (best) {
                        nst_html_value_cps(out, best->val);
                        i = i + 1 + bestlen;
                        continue;
                    }
                }
            }
            /* unknown entity: emit the '&' and rescan (verbatim) */
            nst_cp_push(out, c); i++;
            continue;
        }
        nst_cp_push(out, c); i++;
    }
}

/* Decode one argument value into a fresh string PerlValue. */
static PerlValue *nst_html_pv_decode(PerlValue *v, PerlHash *tbl, int expand) {
    long long n = 0;
    char *s = perl_to_string_dup_len(v, &n);
    NstCpArr in = { NULL, 0, 0 };
    nst_html_input_cps(&in, s, n,
                       (v && v->tag == PERL_STRING && (v->flags & PV_FLAG_UTF8)));
    free(s);
    NstCpArr out = { NULL, 0, 0 };
    nst_html_decode_cps(&out, &in, tbl, expand);
    free(in.v);
    PerlValue *r = nst_html_encode_cps(&out,
        (v && v->tag == PERL_STRING && (v->flags & PV_FLAG_UTF8)) ||
        nst_html_has_wide(&out));
    free(out.v);
    return r;
}

static PerlValue *nst_html_entities(const char *method, PerlArray *args) {
    if (strcmp(method, "UNICODE_SUPPORT") == 0)
        return perl_alloc_int(1);   /* real perl's value (HTML::Parser XS) */
    if (strcmp(method, "decode_entities") == 0 || strcmp(method, "decode") == 0) {
        PerlHash *tbl = perl_glob_get_hash("HTML::Entities::entity2char");
        long long n = (args && args->len) ? args->len : 0;
        if (n == 0) return perl_alloc_string("");
        if (perl_current_wantarray_ctx() == 1 && n > 1) {
            PerlArray *av = perl_array_new();
            for (long long i = 0; i < n; i++)
                perl_array_push_nc(av, nst_html_pv_decode(args->elems[i], tbl, 0));
            return perl_array_to_list_return(av);
        }
        /* scalar (or void) context: the FIRST argument only, extras
           ignored — real perl's XS behaviour (verified) */
        return nst_html_pv_decode(args->elems[0], tbl, 0);
    }
    if (strcmp(method, "_decode_entities") == 0) {
        long long n = (args && args->len) ? args->len : 0;
        if (n < 1) {
            perl_die_croak("insufficient number of arguments for HTML::Entities::_decode_entities");
            return NULL;
        }
        PerlHash *tbl = NULL;
        if (n >= 2) {
            tbl = nst_href(args->elems[1]);
            if (!tbl)
                perl_die_croak("2nd argument must be hash reference");
        }
        int expand = (n >= 3 && args->elems[2] && perl_is_true(args->elems[2])) ? 1 : 0;
        PerlValue *sv = args->elems[0];
        long long slen = 0;
        char *s = perl_to_string_dup_len(sv, &slen);
        NstCpArr in = { NULL, 0, 0 };
        nst_html_input_cps(&in, s, slen,
                           (sv && sv->tag == PERL_STRING && (sv->flags & PV_FLAG_UTF8)));
        free(s);
        NstCpArr out = { NULL, 0, 0 };
        nst_html_decode_cps(&out, &in, tbl, expand);
        free(in.v);
        /* in-place write-back: the XS modifies the string and returns
           undef (the substr-lvalue idiom in runtime.c). The rebuilt
           content decides the encoding: UTF-8 + flag when any code
           point exceeds 255 (or the source was flagged — the XS
           propagates it), single Latin-1 bytes otherwise. */
        int wide = (sv && sv->tag == PERL_STRING && (sv->flags & PV_FLAG_UTF8)) ||
                   nst_html_has_wide(&out);
        char *buf = (char *)malloc((size_t)out.len * 4 + 1);
        long long o = 0;
        for (long long k = 0; k < out.len; k++) {
            long long c = out.v[k];
            if (wide) o += pu_utf8_encode((unsigned char *)buf + o, c);
            else buf[o++] = (char)(c & 0xFF);
        }
        buf[o] = '\0';
        free(out.v);
        if (sv->tag == PERL_STRING) free(sv->sval);
        sv->tag = PERL_STRING;
        sv->sval = buf;
        sv->slen = o;
        if (wide) sv->flags |= PV_FLAG_UTF8;
        else sv->flags &= ~PV_FLAG_UTF8;
        return perl_alloc_undef();
    }
    return NULL;   /* not handled → user sub / normal error path */
}

/* Compress::Raw::Zlib native XS layer — implemented below (needs zlib.h,
   included with the Mojo::Util gzip section). Dispatched from
   perl_stdlib_method for any "Compress::Raw::Zlib*" class; returns NULL for
   a class/method it does not own. */
static PerlValue *nst_zlib_dispatch(PerlValue *obj, const char *method,
                                    PerlArray *args);

PerlValue *perl_stdlib_method(PerlValue *obj, const char *method, PerlArray *args) {
    const char *cls = NULL;
    if (!method) return NULL;
    if (obj && obj->tag == PERL_STRING && obj->sval) cls = obj->sval;
    else if (obj && obj->blessed_class) cls = obj->blessed_class;

    /* Compress::Raw::Zlib: the .pm is inlined (its pure-Perl wrappers —
       Deflate::new/Inflate::new/ParseParameters/AUTOLOAD — work as-is); only
       the XS layer is implemented natively here: the Z_* constants,
       constant(), the _deflateInit/_inflateInit/_inflateScanInit
       constructors, and the stream methods. Stream objects are blessed
       PERL_XS_PTR (mirroring Digest); status returns are dualvars. */
    if (cls && strncmp(cls, "Compress::Raw::Zlib", 19) == 0)
        return nst_zlib_dispatch(obj, method, args);

    /* D375: HTML::Entities — the .pm is inlined but decode_entities /
       _decode_entities / UNICODE_SUPPORT (and the `decode` alias) come
       from HTML::Parser's XS, which perlc does not run; implemented
       natively here (see the section above). */
    if (cls && strcmp(cls, "HTML::Entities") == 0)
        return nst_html_entities(method, args);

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

/* url_escape's $pattern is the BODY of a character class: perl interpolates
   it into s/([$pattern])/sprintf '%%%02X', ord $1/ge, so bytes matching the
   class get escaped. Mojolicious's patterns are a simple subset: an optional
   leading '^' (negation), 'X-Y' ranges, '\X' escapes and literal characters
   (Mojo::Path/URL/Parameters use e.g. '^A-Za-z0-9\-._~!$&\'()*+,;=%:@/',
   Transactor the non-negated '"'). Parse once into ranges, then test bytes. */
typedef struct { unsigned char lo, hi; } url_cls_range;

static void url_cls_parse(const char *pat, size_t plen, int *negated,
                          url_cls_range **out, size_t *out_n) {
    int neg = 0;
    size_t i = 0, n = 0, cap = 0;
    url_cls_range *r = NULL;
    if (plen && pat[0] == '^') { neg = 1; i = 1; }
    while (i < plen) {
        unsigned char lo;
        if (pat[i] == '\\' && i + 1 < plen) { lo = (unsigned char)pat[i + 1]; i += 2; }
        else { lo = (unsigned char)pat[i]; i++; }
        /* 'X-Y' range; a '-' that ends the pattern is a literal (next loop) */
        if (i < plen && pat[i] == '-' && i + 1 < plen) {
            unsigned char hi;
            i++; /* '-' */
            if (pat[i] == '\\' && i + 1 < plen) { hi = (unsigned char)pat[i + 1]; i += 2; }
            else { hi = (unsigned char)pat[i]; i++; }
            if (n == cap) { cap = cap ? cap * 2 : 8; r = realloc(r, cap * sizeof *r); }
            r[n].lo = lo; r[n].hi = hi; n++;
        } else {
            if (n == cap) { cap = cap ? cap * 2 : 8; r = realloc(r, cap * sizeof *r); }
            r[n].lo = lo; r[n].hi = lo; n++;
        }
    }
    *negated = neg; *out = r; *out_n = n;
}

static PerlValue *util_url_esc_pv(PerlValue *v, PerlValue *pattern) {
    long long n = 0;
    char *s = util_dup_s(v, &n);
    const char *pat = NULL;
    int has_pat = 0, neg = 0;
    url_cls_range *ranges = NULL;
    size_t nranges = 0;
    if (pattern != NULL && pattern->tag != PERL_UNDEF) {
        pat = perl_to_string(pattern);
        /* perl truthiness: '' and '0' are false -> default safe set */
        has_pat = (pat && pat[0] && !(pat[0] == '0' && pat[1] == '\0'));
    }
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
        url_cls_parse(pat, strlen(pat), &neg, &ranges, &nranges);
        for (long long i = 0; i < n; i++) {
            char c = s[i];
            int in = 0;
            for (size_t k = 0; k < nranges; k++)
                if ((unsigned char)c >= ranges[k].lo && (unsigned char)c <= ranges[k].hi)
                    { in = 1; break; }
            int esc = neg ? !in : in;   /* negated class: escape what does NOT match */
            if (!esc) { out[o++] = c; }
            else { char h[4]; snprintf(h, sizeof h, "%%%02X", (unsigned char)c);
                   out[o++] = h[0]; out[o++] = h[1]; out[o++] = h[2]; }
        }
        free(ranges);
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

/* ── Compress::Raw::Zlib — native XS layer ─────────────────────────────────
   The .pm stays inlined: its pure-Perl Deflate::new / Inflate::new /
   ParseParameters / AUTOLOAD / windowBits-adjustment run as compiled code.
   Only the XS layer lives here — the Z_* constants (both as directly-called
   subs and through constant()), the module functions (zlib_version, crc32,
   adler32, *_combine, is_zlib*), the _deflateInit/_inflateInit constructors,
   and the stream methods (deflate/inflate/flush/inflateSync, the two
   Reset methods, _deflateParams/deflateTune + the accessors). Objects are
   blessed
   PERL_XS_PTR (mirroring Digest); status returns are dualvars ($!-style: a
   string message plus a numeric code, see PV_DUAL_MARK).

   Dispatch contract (perl_stdlib_method's gate above):
     obj is PERL_XS_PTR            → a stream method (obj is the stream);
     obj is a class string / NULL  → constant / module function / constructor
                                     (obj->sval carries the class name).
   Methods the .pm owns (new, ParseParameters, AUTOLOAD, value, parsed,
   STORABLE_freeze/thaw, deflateParams, InflateScan's inflate/scan/
   createDeflateStream, DESTROY) return NULL so the compiled sub wins —
   perl_dispatch_method runs the native block BEFORE the user-sub lookup.
   Stream cleanup goes through the free hook (perl_zlib_free_pv), NOT a
   DESTROY method (an explicit one would double-free). */

#define ZLIB_FLAG_APPEND         1   /* FLAG_APPEND */
#define ZLIB_FLAG_CRC32          2   /* FLAG_CRC32 / FLAG_CRC */
#define ZLIB_FLAG_ADLER32        4   /* FLAG_ADLER32 / FLAG_ADLER */
#define ZLIB_FLAG_CONSUME_INPUT  8   /* FLAG_CONSUME_INPUT */
#define ZLIB_FLAG_LIMIT_OUTPUT   16  /* FLAG_LIMIT_OUTPUT */

#define ZLIB_STREAM_MAGIC 0x5a537472  /* 'ZStr' */

/* Mirror of Zlib.xs's di_stream (the fields the XS layer actually reads or
   writes). `stream` is the live zlib z_stream; the staging buffer keeps
   next_in valid across calls (real XS points into the caller's SV, which is
   only safe while that SV lives — zlib never writes the input, so a stable
   copy is behaviourally identical and immune to a freed input buffer). */
typedef struct {
    int magic;
    int refcount;
    z_stream stream;
    long long bufsize;
    long long compressedBytes;
    long long uncompressedBytes;
    int last_error;
    int flags;
    int zip_mode;              /* windowBits < 0 */
    unsigned int crc32;        /* running CRC32 over input (deflate) / output (inflate) */
    unsigned int adler32;      /* running Adler32 */
    unsigned int dict_adler;
    int Level, Method, WindowBits, MemLevel, Strategy;
    long long bytesInflated;
    PerlValue *dictionary;     /* owned copy, for inflate's Z_NEED_DICT retry */
    unsigned char *inbuf;      /* staged input */
    long long inbuf_cap;
    unsigned char *dp_out;     /* deflateParams pending output (flushParams) */
    long long dp_outlen;
    unsigned char *window;     /* inflateScanStream (MAGIC_APPEND) */
    int is_inflate;            /* 1 = inflateStream / inflateScanStream */
} PerlZStream;

static PerlZStream *nst_zs(PerlValue *obj) {
    PerlZStream *z;
    if (!obj || obj->tag != PERL_XS_PTR || !obj->pval) return NULL;
    if (!obj->blessed_class) return NULL;
    if (strncmp(obj->blessed_class, "Compress::Raw::Zlib", 19) != 0) return NULL;
    z = (PerlZStream *)obj->pval;
    if (z->magic != ZLIB_STREAM_MAGIC) return NULL;
    return z;
}

void perl_zlib_retain(PerlValue *v) {
    PerlZStream *z = nst_zs(v);
    if (z) z->refcount++;
}

void perl_zlib_free_pv(PerlValue *v) {
    PerlZStream *z;
    if (!v || v->tag != PERL_XS_PTR) return;
    z = nst_zs(v);
    if (!z) return;
    v->pval = NULL;
    if (--z->refcount > 0) return;
    z->magic = 0;
    /* CRZ_deflateEnd / CRZ_inflateEnd — zlib guards a NULL state itself. */
    if (z->is_inflate) inflateEnd(&z->stream);
    else               deflateEnd(&z->stream);
    free(z->inbuf);
    free(z->dp_out);
    free(z->window);
    if (z->dictionary) perl_free(z->dictionary);
    free(z);
}

/* deRef forward declaration (defined in the buffer-helper block below). */
static PerlValue *nst_z_deref_fwd(PerlValue *v, const char *what);

/* Zlib.xs GetErrorString: my_z_errmsg indexed by 2-err, Z_ERRNO → strerror. */
static const char *nst_z_errmsg(int err) {
    switch (err) {
        case Z_NEED_DICT:     return "need dictionary";
        case Z_STREAM_END:    return "stream end";
        case Z_OK:            return "";
        case Z_ERRNO:         return strerror(errno);
        case Z_STREAM_ERROR:  return "stream error";
        case Z_DATA_ERROR:    return "data error";
        case Z_MEM_ERROR:     return "insufficient memory";
        case Z_BUF_ERROR:     return "buffer error";
        case Z_VERSION_ERROR: return "incompatible version";
        default:              return "";
    }
}

/* setDUALstatus: a PERL_STRING carrying the message, with the numeric code in
   _pad_reserved's dualvar slot so perl_to_int/perl_to_float/`==` read it. */
static PerlValue *nst_z_status(int err) {
    PerlValue *pv = perl_alloc_string(nst_z_errmsg(err));
    pv->_pad_reserved = (long long)(PV_DUAL_MARK | (unsigned int)(unsigned)err);
    return pv;
}

/* ── constants ─────────────────────────────────────────────────────────────
   The macro list constants.h generates constant() from. A name absent here is
   NOTFOUND ("X is not a valid Zlib macro"); a name present but whose macro the
   linked zlib does not define is NOTDEF ("Your vendor has not defined Zlib
   macro X, used") — probed against real perl for both. Values come from the
   <zlib.h> actually linked, so they always match the runtime zlib. */
static const char *nst_z_macro_names[] = {
    "DEF_WBITS", "MAX_MEM_LEVEL", "MAX_WBITS", "OS_CODE", "ZLIBNG_VERNUM",
    "ZLIBNG_VER_MAJOR", "ZLIBNG_VER_MINOR", "ZLIBNG_VER_MODIFIED",
    "ZLIBNG_VER_REVISION", "Z_ASCII", "Z_BEST_COMPRESSION", "Z_BEST_SPEED",
    "Z_BINARY", "Z_BLOCK", "Z_BUF_ERROR", "Z_DATA_ERROR",
    "Z_DEFAULT_COMPRESSION", "Z_DEFAULT_STRATEGY", "Z_DEFLATED", "Z_ERRNO",
    "Z_FILTERED", "Z_FINISH", "Z_FIXED", "Z_FULL_FLUSH", "Z_HUFFMAN_ONLY",
    "Z_MEM_ERROR", "Z_NEED_DICT", "Z_NO_COMPRESSION", "Z_NO_FLUSH", "Z_OK",
    "Z_PARTIAL_FLUSH", "Z_RLE", "Z_STREAM_END", "Z_STREAM_ERROR",
    "Z_SYNC_FLUSH", "Z_UNKNOWN", "Z_VERSION_ERROR", "ZLIBNG_VERSION",
    "ZLIB_VERSION", "Z_NULL", "Z_TREES", NULL
};

/* 1 = IV value, 2 = string value, 0 = NOTDEF (listed, macro undefined),
   -1 = NOTFOUND (not a Zlib macro at all). */
static int nst_z_const_lookup(const char *name, long long *ival, const char **sval) {
    int listed = 0, i;
    for (i = 0; nst_z_macro_names[i]; i++)
        if (!strcmp(name, nst_z_macro_names[i])) { listed = 1; break; }
    if (!listed) return -1;
#define ZC_IV(mac)   do { *ival = (long long)(mac); return 1; } while (0)
#define ZC_PV(mac)   do { *sval = (mac); return 2; } while (0)
#ifdef MAX_MEM_LEVEL
    if (!strcmp(name, "MAX_MEM_LEVEL")) ZC_IV(MAX_MEM_LEVEL);
#endif
#ifdef MAX_WBITS
    if (!strcmp(name, "MAX_WBITS")) ZC_IV(MAX_WBITS);
#endif
#ifdef Z_ASCII
    if (!strcmp(name, "Z_ASCII")) ZC_IV(Z_ASCII);
#endif
#ifdef Z_BEST_COMPRESSION
    if (!strcmp(name, "Z_BEST_COMPRESSION")) ZC_IV(Z_BEST_COMPRESSION);
#endif
#ifdef Z_BEST_SPEED
    if (!strcmp(name, "Z_BEST_SPEED")) ZC_IV(Z_BEST_SPEED);
#endif
#ifdef Z_BINARY
    if (!strcmp(name, "Z_BINARY")) ZC_IV(Z_BINARY);
#endif
#ifdef Z_BLOCK
    if (!strcmp(name, "Z_BLOCK")) ZC_IV(Z_BLOCK);
#endif
#ifdef Z_BUF_ERROR
    if (!strcmp(name, "Z_BUF_ERROR")) ZC_IV(Z_BUF_ERROR);
#endif
#ifdef Z_DATA_ERROR
    if (!strcmp(name, "Z_DATA_ERROR")) ZC_IV(Z_DATA_ERROR);
#endif
#ifdef Z_DEFAULT_COMPRESSION
    if (!strcmp(name, "Z_DEFAULT_COMPRESSION")) ZC_IV(Z_DEFAULT_COMPRESSION);
#endif
#ifdef Z_DEFAULT_STRATEGY
    if (!strcmp(name, "Z_DEFAULT_STRATEGY")) ZC_IV(Z_DEFAULT_STRATEGY);
#endif
#ifdef Z_DEFLATED
    if (!strcmp(name, "Z_DEFLATED")) ZC_IV(Z_DEFLATED);
#endif
#ifdef Z_ERRNO
    if (!strcmp(name, "Z_ERRNO")) ZC_IV(Z_ERRNO);
#endif
#ifdef Z_FILTERED
    if (!strcmp(name, "Z_FILTERED")) ZC_IV(Z_FILTERED);
#endif
#ifdef Z_FINISH
    if (!strcmp(name, "Z_FINISH")) ZC_IV(Z_FINISH);
#endif
#ifdef Z_FIXED
    if (!strcmp(name, "Z_FIXED")) ZC_IV(Z_FIXED);
#endif
#ifdef Z_FULL_FLUSH
    if (!strcmp(name, "Z_FULL_FLUSH")) ZC_IV(Z_FULL_FLUSH);
#endif
#ifdef Z_HUFFMAN_ONLY
    if (!strcmp(name, "Z_HUFFMAN_ONLY")) ZC_IV(Z_HUFFMAN_ONLY);
#endif
#ifdef Z_MEM_ERROR
    if (!strcmp(name, "Z_MEM_ERROR")) ZC_IV(Z_MEM_ERROR);
#endif
#ifdef Z_NEED_DICT
    if (!strcmp(name, "Z_NEED_DICT")) ZC_IV(Z_NEED_DICT);
#endif
#ifdef Z_NO_COMPRESSION
    if (!strcmp(name, "Z_NO_COMPRESSION")) ZC_IV(Z_NO_COMPRESSION);
#endif
#ifdef Z_NO_FLUSH
    if (!strcmp(name, "Z_NO_FLUSH")) ZC_IV(Z_NO_FLUSH);
#endif
#ifdef Z_OK
    if (!strcmp(name, "Z_OK")) ZC_IV(Z_OK);
#endif
#ifdef Z_PARTIAL_FLUSH
    if (!strcmp(name, "Z_PARTIAL_FLUSH")) ZC_IV(Z_PARTIAL_FLUSH);
#endif
#ifdef Z_RLE
    if (!strcmp(name, "Z_RLE")) ZC_IV(Z_RLE);
#endif
#ifdef Z_STREAM_END
    if (!strcmp(name, "Z_STREAM_END")) ZC_IV(Z_STREAM_END);
#endif
#ifdef Z_STREAM_ERROR
    if (!strcmp(name, "Z_STREAM_ERROR")) ZC_IV(Z_STREAM_ERROR);
#endif
#ifdef Z_SYNC_FLUSH
    if (!strcmp(name, "Z_SYNC_FLUSH")) ZC_IV(Z_SYNC_FLUSH);
#endif
#ifdef Z_UNKNOWN
    if (!strcmp(name, "Z_UNKNOWN")) ZC_IV(Z_UNKNOWN);
#endif
#ifdef Z_VERSION_ERROR
    if (!strcmp(name, "Z_VERSION_ERROR")) ZC_IV(Z_VERSION_ERROR);
#endif
#ifdef ZLIB_VERSION
    if (!strcmp(name, "ZLIB_VERSION")) ZC_PV(ZLIB_VERSION);
#endif
#ifdef Z_NULL
    if (!strcmp(name, "Z_NULL")) ZC_IV(Z_NULL);
#endif
#if defined(Z_TREES) && ZLIB_VERNUM >= 0x1240
    if (!strcmp(name, "Z_TREES")) ZC_IV(Z_TREES);
#endif
    /* DEF_WBITS, OS_CODE, ZLIBNG_* : listed but not defined by this zlib. */
    return 0;
#undef ZC_IV
#undef ZC_PV
}

/* constant(NAME) — the XSUB's push contract: success pushes (undef, value);
   NOTFOUND/NOTDEF push a single error string. perl_array_to_list_return
   reduces to the last element in scalar/void context, which matches the
   probed real-perl behaviour exactly. */
static PerlValue *nst_z_constant_call(PerlValue *arg) {
    char *name = arg ? perl_to_string_dup(arg) : strdup("");
    long long ival = 0;
    const char *sval = NULL;
    PerlArray *av = perl_array_new();
    int kind = nst_z_const_lookup(name ? name : "", &ival, &sval);
    char buf[320];
    if (kind == 1 || kind == 2) {
        perl_array_push_nc(av, perl_alloc_undef());
        perl_array_push_nc(av, kind == 1 ? perl_alloc_int(ival)
                                         : perl_alloc_string(sval ? sval : ""));
    } else if (kind == 0) {
        snprintf(buf, sizeof buf,
                 "Your vendor has not defined Zlib macro %s, used", name);
        perl_array_push_nc(av, perl_alloc_string(buf));
    } else {
        snprintf(buf, sizeof buf, "%s is not a valid Zlib macro", name);
        perl_array_push_nc(av, perl_alloc_string(buf));
    }
    free(name);
    return perl_array_to_list_return(av);
}

/* A directly-called constant sub (Z_OK(), MAX_WBITS(), ...): returns the
   value; a NOTDEF macro dies with the vendor message (probed: real perl
   dies), an unlisted name is not handled here (returns NULL → the normal
   "Undefined subroutine" path, standing in for the .pm's AUTOLOAD→croak). */
static PerlValue *nst_z_constant_sub(const char *name) {
    long long ival = 0;
    const char *sval = NULL;
    int kind = nst_z_const_lookup(name, &ival, &sval);
    if (kind == 1) return perl_alloc_int(ival);
    if (kind == 2) return perl_alloc_string(sval ? sval : "");
    if (kind == 0)
        perl_die_croak("Your vendor has not defined Zlib macro %s, used", name);
    return NULL;
}

/* ── module functions ────────────────────────────────────────────────────── */

static PerlValue *nst_z_crc32_fn(PerlArray *args) {
    PerlValue *bufv = (args && args->len > 0) ? args->elems[0] : perl_alloc_undef();
    PerlValue *cell = nst_z_deref_fwd(bufv, "crc32");
    long long len = 0, off = 0;
    char *bytes = cell ? perl_to_string_dup_len(cell, &len) : strdup("");
    unsigned int crc = 0;
    if (args && args->len > 1 && args->elems[1]->tag != PERL_UNDEF)
        crc = (unsigned int)perl_to_int(args->elems[1]);
    if (args && args->len > 2) off = perl_to_int(args->elems[2]);
    if (off > len) {
        free(bytes);
        perl_die_croak("Offset out of range in Compress::Raw::Zlib::crc32");
    }
    crc = (unsigned int)crc32(crc, (const Bytef *)(bytes ? bytes + off : (const char *)""),
                              (uInt)(len - off));
    free(bytes);
    return perl_alloc_int((long long)crc);
}

static PerlValue *nst_z_adler32_fn(PerlArray *args) {
    PerlValue *bufv = (args && args->len > 0) ? args->elems[0] : perl_alloc_undef();
    PerlValue *cell = nst_z_deref_fwd(bufv, "adler32");
    long long len = 0;
    char *bytes = cell ? perl_to_string_dup_len(cell, &len) : strdup("");
    unsigned int adler = (unsigned int)adler32(0L, Z_NULL, 0);
    if (args && args->len > 1 && args->elems[1]->tag != PERL_UNDEF)
        adler = (unsigned int)perl_to_int(args->elems[1]);
    adler = (unsigned int)adler32(adler, (const Bytef *)(bytes ? bytes : (const char *)""),
                                  (uInt)len);
    free(bytes);
    return perl_alloc_int((long long)adler);
}

/* ── buffer helpers (deRef / deRef_l) ────────────────────────────────────── */

/* deRef: deref one level when the argument is a SCALAR reference; croak as
   the XS does for an array/hash/code referent or a ref-to-ref; undef is
   treated as "". Returns the cell to read from (borrowed — never freed
   here). */
static PerlValue *nst_z_deref_fwd(PerlValue *v, const char *what) {
    if (!v) return NULL;
    if (v->tag == PERL_REF_SCALAR) {
        PerlValue *r = (PerlValue *)v->pval;
        if (!r) return NULL;
        if (r->tag == PERL_REF_ARRAY || r->tag == PERL_REF_HASH ||
            r->tag == PERL_CODE_REF)
            perl_die_croak("%s: buffer parameter is not a SCALAR reference", what);
        if (r->tag == PERL_REF_SCALAR)
            perl_die_croak("%s: buffer parameter is a reference to a reference", what);
        return r;
    }
    return v;
}

/* deRef_l: like nst_z_deref_fwd, plus the read-only croak and the undef
   wipe-to-"" that deRef_l performs. Returns the writable cell. */
static PerlValue *nst_z_out_cell(PerlValue *v, const char *what) {
    PerlValue *cell = nst_z_deref_fwd(v, what);
    if (!cell) {
        /* a bare undef / blessed-non-scalar: work on a fresh empty cell the
           caller will not see — matches XS deRef_l's newSVpv("") fallback
           for the read-only/undef edge. */
        return NULL;
    }
    if (cell->flags & PV_FLAG_IMMORTAL)
        perl_die_croak("%s: buffer parameter is read-only", what);
    if (cell->tag == PERL_UNDEF) {
        PerlValue *e = perl_alloc_string("");
        perl_assign(cell, e);
        perl_free(e);
    }
    return cell;
}

/* Stage `len` bytes of input into the stream's stable buffer; set
   next_in/avail_in. Returns 0 on success. */
static int nst_z_stage_input(PerlZStream *z, const char *bytes, long long len) {
    if (len > z->inbuf_cap) {
        unsigned char *nb = realloc(z->inbuf, (size_t)len + 1);
        if (!nb) return -1;
        z->inbuf = nb;
        z->inbuf_cap = len + 1;
    }
    if (len > 0 && bytes) memcpy(z->inbuf, bytes, (size_t)len);
    z->stream.next_in = z->inbuf;
    z->stream.avail_in = (uInt)len;
    return 0;
}

/* ConsumeInput/LimitOutput input fix-up: truncate the input cell to the
   unconsumed remainder and move it to the front (XS SvCUR_set + Move). */
static void nst_z_fixup_input(PerlZStream *z, PerlValue *cell) {
    long long avail = (long long)z->stream.avail_in;
    unsigned char *rem = z->stream.next_in;
    PerlValue *ns;
    if (!cell) return;
    ns = perl_alloc_string_len((const char *)(rem ? rem : (const unsigned char *)""), avail);
    perl_assign(cell, ns);
    perl_free(ns);
}

/* ── stream constructors ─────────────────────────────────────────────────── */

/* _deflateInit / _inflateInit / _inflateScanInit. The .pm's new() tail-calls
   these, so their return IS new()'s return: list context → (obj, status),
   scalar/void → obj. On init failure the object is undef (probed: real
   perl's sv_setref_pv(NULL) yields undef), so list → (undef, status),
   scalar → undef. `dict` is the Dictionary parameter (string or scalar ref). */
static PerlValue *nst_z_dict_bytes(PerlValue *dict, long long *out_len) {
    PerlValue *cell;
    *out_len = 0;
    if (!dict || dict->tag == PERL_UNDEF) return NULL;
    cell = (dict->tag == PERL_REF_SCALAR) ? (PerlValue *)dict->pval : dict;
    if (!cell || cell->tag != PERL_STRING || cell->slen <= 0) return NULL;
    *out_len = cell->slen;
    return (PerlValue *)cell;
}

static PerlValue *nst_z_ctor_finish(PerlZStream *z, const char *cls, int err) {
    PerlValue *obj;
    if (err != Z_OK) {
        /* Free the half-built stream; the object is undef (probed). */
        if (z->stream.state) {
            if (z->is_inflate) inflateEnd(&z->stream);
            else               deflateEnd(&z->stream);
        }
        free(z->inbuf);
        free(z->dp_out);
        free(z->window);
        if (z->dictionary) perl_free(z->dictionary);
        free(z);
        if (perl_current_wantarray_ctx() == 1) {
            PerlArray *av = perl_array_new();
            perl_array_push_nc(av, perl_alloc_undef());
            perl_array_push_nc(av, nst_z_status(err));
            return perl_array_to_list_return(av);
        }
        return perl_alloc_undef();
    }
    obj = perl_alloc_xs_ptr(z);
    obj->blessed_class = strdup(cls);
    if (perl_current_wantarray_ctx() == 1) {
        PerlArray *av = perl_array_new();
        perl_array_push_nc(av, obj);            /* takes ownership */
        perl_array_push_nc(av, nst_z_status(err));
        return perl_array_to_list_return(av);
    }
    return obj;
}

static PerlValue *nst_z_deflate_init(PerlArray *args) {
    PerlZStream *z = calloc(1, sizeof *z);
    int flags = (args && args->len > 0) ? (int)perl_to_int(args->elems[0]) : 0;
    int level = (args && args->len > 1) ? (int)perl_to_int(args->elems[1]) : Z_DEFAULT_COMPRESSION;
    int method = (args && args->len > 2) ? (int)perl_to_int(args->elems[2]) : Z_DEFLATED;
    int windowBits = (args && args->len > 3) ? (int)perl_to_int(args->elems[3]) : MAX_WBITS;
    int memLevel = (args && args->len > 4) ? (int)perl_to_int(args->elems[4]) : MAX_MEM_LEVEL;
    int strategy = (args && args->len > 5) ? (int)perl_to_int(args->elems[5]) : Z_DEFAULT_STRATEGY;
    long long bufsize = (args && args->len > 6) ? perl_to_int(args->elems[6]) : 4096;
    PerlValue *dict = (args && args->len > 7) ? args->elems[7] : NULL;
    PerlValue *dict_cell;
    long long dict_len = 0;
    int err;
    if (!z) return perl_alloc_undef();
    z->magic = ZLIB_STREAM_MAGIC;
    z->refcount = 1;
    z->is_inflate = 0;
    z->Level = level; z->Method = method; z->WindowBits = windowBits;
    z->MemLevel = memLevel; z->Strategy = strategy;
    z->zip_mode = windowBits < 0;
    err = deflateInit2(&z->stream, level, method, windowBits, memLevel, strategy);
    dict_cell = nst_z_dict_bytes(dict, &dict_len);
    if (err == Z_OK && dict_cell) {
        err = deflateSetDictionary(&z->stream, (const Bytef *)dict_cell->sval,
                                   (uInt)dict_len);
        if (err == Z_OK) z->dict_adler = z->stream.adler;
    }
    if (err != Z_OK) return nst_z_ctor_finish(z, "Compress::Raw::Zlib::deflateStream", err);
    /* PostInitStream */
    z->bufsize = bufsize < 1 ? 1 : bufsize;
    z->compressedBytes = z->uncompressedBytes = 0;
    z->last_error = 0;
    z->flags = flags;
    if (flags & ZLIB_FLAG_CRC32)   z->crc32   = (unsigned int)crc32(0L, Z_NULL, 0);
    if (flags & ZLIB_FLAG_ADLER32) z->adler32 = (unsigned int)adler32(0L, Z_NULL, 0);
    return nst_z_ctor_finish(z, "Compress::Raw::Zlib::deflateStream", Z_OK);
}

static PerlValue *nst_z_inflate_init(PerlArray *args, int scan) {
    PerlZStream *z = calloc(1, sizeof *z);
    int flags = (args && args->len > 0) ? (int)perl_to_int(args->elems[0]) : 0;
    int windowBits = (args && args->len > 1) ? (int)perl_to_int(args->elems[1]) : MAX_WBITS;
    long long bufsize = (args && args->len > 2) ? perl_to_int(args->elems[2]) : 4096;
    PerlValue *dict = (args && args->len > 3) ? args->elems[3] : NULL;
    PerlValue *dict_cell;
    long long dict_len = 0;
    int err;
    const char *cls = scan ? "Compress::Raw::Zlib::inflateScanStream"
                           : "Compress::Raw::Zlib::inflateStream";
    if (!z) return perl_alloc_undef();
    z->magic = ZLIB_STREAM_MAGIC;
    z->refcount = 1;
    z->is_inflate = 1;
    z->WindowBits = windowBits;
    z->zip_mode = windowBits < 0;
    err = inflateInit2(&z->stream, windowBits);
    dict_cell = nst_z_dict_bytes(dict, &dict_len);
    if (err == Z_OK && dict_cell) {
        if (windowBits < 0) {
            /* zlib ≥ 1.2.2.1 allows a dictionary with raw inflate. */
            err = inflateSetDictionary(&z->stream, (const Bytef *)dict_cell->sval,
                                       (uInt)dict_len);
        } else {
            /* Keep a copy for the Z_NEED_DICT retry inside inflate(). */
            z->dictionary = perl_clone(dict_cell);
        }
    }
    if (err != Z_OK) return nst_z_ctor_finish(z, cls, err);
    if (scan) z->window = malloc(32768);   /* MAGIC_APPEND WINDOW_SIZE */
    /* PostInitStream */
    z->bufsize = bufsize < 1 ? 1 : bufsize;
    z->compressedBytes = z->uncompressedBytes = 0;
    z->last_error = 0;
    z->flags = flags;
    if (flags & ZLIB_FLAG_CRC32)   z->crc32   = (unsigned int)crc32(0L, Z_NULL, 0);
    if (flags & ZLIB_FLAG_ADLER32) z->adler32 = (unsigned int)adler32(0L, Z_NULL, 0);
    return nst_z_ctor_finish(z, cls, Z_OK);
}

/* ── output buffer model ───────────────────────────────────────────────────
   Real XS writes through the output SV's buffer (SvPVX/SvLEN/SvCUR/Sv_Grow).
   perlc strings are exactly sized, so the buffer is modelled explicitly:
   obuf/ocap mirror SvPVX/SvLEN, owrite mirrors cur_length, and the final
   SvCUR_set becomes a single perl_assign of obuf[0..written). The arithmetic
   below mirrors Zlib.xs literally (cur_length/increment/bufinc/avail_out),
   so the grow points, the LIMIT_OUTPUT break, and the byte accounting all
   match. */

typedef struct {
    unsigned char *obuf;
    long long ocap;     /* mirrors SvLEN */
    long long owrite;   /* mirrors cur_length (bytes used, incl. prefix) */
    long long bufinc;
    long long prefix;
} ZOutBuf;

/* Set up the output buffer from the (already deref'd, wiped) cell. */
static int nst_z_out_setup(ZOutBuf *ob, PerlValue *cell, int is_inflate,
                           int limit_output, int append, long long bufsize) {
    long long cur = 0;
    if (cell && cell->tag == PERL_STRING) cur = cell->slen;
    if (!append) cur = 0;                     /* SvCUR_set(output, 0) */
    ob->prefix = ob->owrite = cur;
    ob->ocap = cur + 1;                       /* SvLEN == slen+1 (exactly sized) */
    ob->obuf = malloc((size_t)ob->ocap + 1);
    if (!ob->obuf) return -1;
    ob->obuf[0] = '\0';
    if (cur > 0 && cell && cell->tag == PERL_STRING && cell->sval)
        memcpy(ob->obuf, cell->sval, (size_t)cur);
    ob->bufinc = bufsize;
    /* XS: if (SvLEN(output)) { ... if (LIMIT && SvLEN-cur-1 < bufinc) Grow;
       if (SvLEN > cur+1) { next_out = ...+cur; avail_out = SvLEN-cur-1; } } */
    if (limit_output && ob->ocap - ob->owrite - 1 < ob->bufinc) {
        long long ncap = ob->bufinc + ob->owrite + 1;
        unsigned char *nb = realloc(ob->obuf, (size_t)ncap + 1);
        if (!nb) { free(ob->obuf); return -1; }
        ob->obuf = nb;
        ob->ocap = ncap;
    }
    return 0;
}

static void nst_z_out_free(ZOutBuf *ob) {
    free(ob->obuf);
    ob->obuf = NULL;
}

/* ── deflate ─────────────────────────────────────────────────────────────── */

static PerlValue *nst_z_deflate(PerlZStream *z, PerlArray *args) {
    PerlValue *in_arg  = (args && args->len > 0) ? args->elems[0] : perl_alloc_undef();
    PerlValue *out_arg = (args && args->len > 1) ? args->elems[1] : perl_alloc_undef();
    PerlValue *in_cell  = nst_z_deref_fwd(in_arg, "deflate");
    PerlValue *out_cell = nst_z_out_cell(out_arg, "deflate");
    long long in_len = 0;
    char *in_bytes = in_cell ? perl_to_string_dup_len(in_cell, &in_len) : strdup("");
    ZOutBuf ob;
    long long cur_length, increment, prefix;
    int ret = Z_OK;

    if (z->flags & ZLIB_FLAG_CRC32)
        z->crc32 = (unsigned int)crc32(z->crc32,
            (const Bytef *)(in_bytes ? in_bytes : (const char *)""), (uInt)in_len);
    if (z->flags & ZLIB_FLAG_ADLER32)
        z->adler32 = (unsigned int)adler32(z->adler32,
            (const Bytef *)(in_bytes ? in_bytes : (const char *)""), (uInt)in_len);

    if (nst_z_stage_input(z, in_bytes, in_len) != 0) {
        free(in_bytes);
        return nst_z_status(Z_MEM_ERROR);
    }
    free(in_bytes);

    if (nst_z_out_setup(&ob, out_cell, 0, (z->flags & ZLIB_FLAG_LIMIT_OUTPUT) != 0,
                        (z->flags & ZLIB_FLAG_APPEND) != 0, z->bufsize) != 0)
        return nst_z_status(Z_MEM_ERROR);

    /* Consume any output stashed by a previous _deflateParams (flushParams). */
    if (z->dp_outlen > 0) {
        long long plen = z->dp_outlen;
        if (ob.ocap - ob.owrite < plen) {
            long long ncap = ob.ocap + plen + 1;
            unsigned char *nb = realloc(ob.obuf, (size_t)ncap + 1);
            if (nb) { ob.obuf = nb; ob.ocap = ncap; }
        }
        if (ob.ocap - ob.owrite >= plen) {
            memcpy(ob.obuf + ob.owrite, z->dp_out, (size_t)plen);
            ob.owrite += plen;
            z->dp_outlen = 0;
            free(z->dp_out);
            z->dp_out = NULL;
        }
    }

    prefix = cur_length = ob.owrite;
    increment = ob.ocap - cur_length;
    z->stream.next_out = ob.obuf + cur_length;
    z->stream.avail_out = (uInt)increment;

    while (z->stream.avail_in != 0) {
        if (z->stream.avail_out == 0) {
            long long ncap = ob.ocap + ob.bufinc;
            unsigned char *nb = realloc(ob.obuf, (size_t)ncap + 1);
            if (!nb) { ret = Z_MEM_ERROR; break; }
            ob.obuf = nb;
            ob.ocap = ncap;
            cur_length += increment;
            ob.owrite = cur_length;
            z->stream.next_out = ob.obuf + cur_length;
            increment = ob.bufinc;
            z->stream.avail_out = (uInt)increment;
            ob.bufinc *= 2;
        }
        ret = deflate(&z->stream, Z_NO_FLUSH);
        if (ret != Z_OK) break;
    }

    z->compressedBytes += cur_length + increment - prefix - (long long)z->stream.avail_out;
    z->uncompressedBytes += in_len - (long long)z->stream.avail_in;
    z->last_error = ret;
    if (ret == Z_OK) {
        long long written = (long long)(z->stream.next_out - ob.obuf);
        if (written < 0) written = 0;
        if (out_cell) {
            PerlValue *ns = perl_alloc_string_len((const char *)ob.obuf, written);
            perl_assign(out_cell, ns);
            perl_free(ns);
        }
    }
    nst_z_out_free(&ob);
    return nst_z_status(ret);
}

/* ── flush ───────────────────────────────────────────────────────────────── */

static PerlValue *nst_z_flush(PerlZStream *z, PerlArray *args) {
    PerlValue *out_arg = (args && args->len > 0) ? args->elems[0] : perl_alloc_undef();
    int f = (args && args->len > 1) ? (int)perl_to_int(args->elems[1]) : Z_FINISH;
    PerlValue *out_cell = nst_z_out_cell(out_arg, "flush");
    ZOutBuf ob;
    long long cur_length, increment, prefix, availableout;
    int ret = Z_OK;

    if (nst_z_out_setup(&ob, out_cell, 0, (z->flags & ZLIB_FLAG_LIMIT_OUTPUT) != 0,
                        (z->flags & ZLIB_FLAG_APPEND) != 0, z->bufsize) != 0)
        return nst_z_status(Z_MEM_ERROR);

    if (z->dp_outlen > 0) {
        long long plen = z->dp_outlen;
        if (ob.ocap - ob.owrite < plen) {
            long long ncap = ob.ocap + plen + 1;
            unsigned char *nb = realloc(ob.obuf, (size_t)ncap + 1);
            if (nb) { ob.obuf = nb; ob.ocap = ncap; }
        }
        if (ob.ocap - ob.owrite >= plen) {
            memcpy(ob.obuf + ob.owrite, z->dp_out, (size_t)plen);
            ob.owrite += plen;
            z->dp_outlen = 0;
            free(z->dp_out);
            z->dp_out = NULL;
        }
    }

    prefix = cur_length = ob.owrite;
    increment = ob.ocap - cur_length;
    z->stream.next_out = ob.obuf + cur_length;
    z->stream.avail_out = (uInt)increment;

    for (;;) {
        if (z->stream.avail_out == 0) {
            long long ncap = ob.ocap + ob.bufinc;
            unsigned char *nb = realloc(ob.obuf, (size_t)ncap + 1);
            if (!nb) { ret = Z_MEM_ERROR; break; }
            ob.obuf = nb;
            ob.ocap = ncap;
            cur_length += increment;
            ob.owrite = cur_length;
            z->stream.next_out = ob.obuf + cur_length;
            increment = ob.bufinc;
            z->stream.avail_out = (uInt)increment;
            ob.bufinc *= 2;
        }
        availableout = (long long)z->stream.avail_out;
        ret = deflate(&z->stream, f);
        /* Ignore the second of two consecutive flushes: */
        if (availableout == (long long)z->stream.avail_out && ret == Z_BUF_ERROR)
            ret = Z_OK;
        /* deflate has finished flushing only when it hasn't used up all the
           available space in the output buffer: */
        if (z->stream.avail_out != 0 || ret != Z_OK)
            break;
    }

    ret = (ret == Z_STREAM_END ? Z_OK : ret);
    z->last_error = ret;
    z->compressedBytes += cur_length + increment - prefix - (long long)z->stream.avail_out;
    if (ret == Z_OK) {
        long long written = (long long)(z->stream.next_out - ob.obuf);
        if (written < 0) written = 0;
        if (out_cell) {
            PerlValue *ns = perl_alloc_string_len((const char *)ob.obuf, written);
            perl_assign(out_cell, ns);
            perl_free(ns);
        }
    }
    nst_z_out_free(&ob);
    return nst_z_status(ret);
}

/* ── inflate ─────────────────────────────────────────────────────────────── */

static PerlValue *nst_z_inflate(PerlZStream *z, PerlArray *args) {
    PerlValue *in_arg  = (args && args->len > 0) ? args->elems[0] : perl_alloc_undef();
    PerlValue *out_arg = (args && args->len > 1) ? args->elems[1] : perl_alloc_undef();
    PerlValue *in_cell  = nst_z_deref_fwd(in_arg, "inflate");
    PerlValue *out_cell = nst_z_out_cell(out_arg, "inflate");
    long long in_len = 0, origlen = 0;
    char *in_bytes = in_cell ? perl_to_string_dup_len(in_cell, &in_len) : strdup("");
    ZOutBuf ob;
    long long cur_length = 0, increment = 0, prefix_length = 0;
    int ret = Z_OK;
    int limit   = (z->flags & ZLIB_FLAG_LIMIT_OUTPUT)  != 0;
    int consume = (z->flags & ZLIB_FLAG_CONSUME_INPUT) != 0;
    int append  = (z->flags & ZLIB_FLAG_APPEND)        != 0;

    if (consume && in_cell && (in_cell->flags & PV_FLAG_IMMORTAL))
        perl_die_croak("Compress::Raw::Zlib::Inflate::inflate input parameter "
                       "cannot be read-only when ConsumeInput is specified");

    origlen = in_len;
    if (nst_z_stage_input(z, in_bytes, in_len) != 0) {
        free(in_bytes);
        return nst_z_status(Z_MEM_ERROR);
    }
    free(in_bytes);

    if (nst_z_out_setup(&ob, out_cell, 1, limit, append, z->bufsize) != 0)
        return nst_z_status(Z_MEM_ERROR);

    /* XS: avail_out starts at 0 ("assume no output buffer"); the stream output
       pointers are only set up when there is spare capacity (SvLEN > cur+1),
       which with exactly-sized strings happens only via the LIMIT_OUTPUT
       grow inside nst_z_out_setup. */
    prefix_length = cur_length = ob.owrite;
    z->stream.next_out = ob.obuf + cur_length;
    z->stream.avail_out = 0;
    if (ob.ocap > cur_length + 1) {
        increment = ob.ocap - cur_length - 1;
        z->stream.avail_out = (uInt)increment;
    } else {
        increment = 0;
    }

    z->bytesInflated = 0;
    ret = Z_OK;

    while (ret == Z_OK) {
        if (z->stream.avail_out == 0) {
            long long ncap = ob.ocap + ob.bufinc + 1;
            unsigned char *nb = realloc(ob.obuf, (size_t)ncap + 1);
            if (!nb) { ret = Z_MEM_ERROR; break; }
            ob.obuf = nb;
            ob.ocap = ncap;
            cur_length += increment;
            ob.owrite = cur_length;
            z->stream.next_out = ob.obuf + cur_length;
            increment = ob.bufinc;
            z->stream.avail_out = (uInt)increment;
            ob.bufinc *= 2;
        }
        ret = inflate(&z->stream, Z_SYNC_FLUSH);

        if (ret == Z_NEED_DICT && z->dictionary &&
            z->dictionary->tag == PERL_STRING && z->dictionary->slen > 0) {
            z->dict_adler = z->stream.adler;
            ret = inflateSetDictionary(&z->stream,
                (const Bytef *)z->dictionary->sval, (uInt)z->dictionary->slen);
            if (ret == Z_OK) continue;
        }

        if (limit && (ret == Z_OK || ret == Z_BUF_ERROR)) {
            if (z->stream.avail_out == 0) ret = Z_BUF_ERROR;
            break;
        }
        if (ret == Z_STREAM_ERROR || ret == Z_MEM_ERROR ||
            ret == Z_DATA_ERROR || ret == Z_STREAM_END)
            break;
        if (ret == Z_BUF_ERROR) {
            if (z->stream.avail_out == 0) continue;
            if (z->stream.avail_in == 0) { ret = Z_OK; break; }
        }
    }

    z->last_error = ret;
    if (ret == Z_OK || ret == Z_STREAM_END || ret == Z_BUF_ERROR || ret == Z_DATA_ERROR) {
        long long written = (long long)(z->stream.next_out - ob.obuf) - prefix_length;
        if (written < 0) written = 0;
        z->bytesInflated = written;
        z->uncompressedBytes += written;
        z->compressedBytes += origlen - (long long)z->stream.avail_in;
        if (out_cell) {
            PerlValue *ns = perl_alloc_string_len((const char *)ob.obuf,
                                                  prefix_length + written);
            perl_assign(out_cell, ns);
            perl_free(ns);
        }
        if (z->flags & ZLIB_FLAG_CRC32)
            z->crc32 = (unsigned int)crc32(z->crc32, ob.obuf + prefix_length,
                                           (uInt)written);
        if (z->flags & ZLIB_FLAG_ADLER32)
            z->adler32 = (unsigned int)adler32(z->adler32, ob.obuf + prefix_length,
                                               (uInt)written);
        if (consume || limit)
            nst_z_fixup_input(z, in_cell);
    }
    nst_z_out_free(&ob);
    return nst_z_status(ret);
}

/* ── inflateSync ─────────────────────────────────────────────────────────── */

static PerlValue *nst_z_inflate_sync(PerlZStream *z, PerlArray *args) {
    PerlValue *in_arg = (args && args->len > 0) ? args->elems[0] : perl_alloc_undef();
    PerlValue *in_cell = nst_z_deref_fwd(in_arg, "inflateSync");
    long long in_len = 0;
    char *in_bytes = in_cell ? perl_to_string_dup_len(in_cell, &in_len) : strdup("");
    int ret;
    if (nst_z_stage_input(z, in_bytes, in_len) != 0) {
        free(in_bytes);
        return nst_z_status(Z_MEM_ERROR);
    }
    free(in_bytes);
    /* inflateSync doesn't create any output */
    z->stream.next_out = NULL;
    z->stream.avail_out = 0;
    ret = inflateSync(&z->stream);
    z->last_error = ret;
    /* fix the input buffer (always, per the XS) */
    nst_z_fixup_input(z, in_cell);
    return nst_z_status(ret);
}

/* ── resets ──────────────────────────────────────────────────────────────── */

static void nst_z_post_init(PerlZStream *z) {
    z->compressedBytes = z->uncompressedBytes = 0;
    z->last_error = 0;
    if (z->flags & ZLIB_FLAG_CRC32)
        z->crc32 = (unsigned int)crc32(0L, Z_NULL, 0);
    if (z->flags & ZLIB_FLAG_ADLER32)
        z->adler32 = (unsigned int)adler32(0L, Z_NULL, 0);
}

static PerlValue *nst_z_deflate_reset(PerlZStream *z) {
    int ret = deflateReset(&z->stream);
    if (ret == Z_OK) nst_z_post_init(z);
    return nst_z_status(ret);
}

static PerlValue *nst_z_inflate_reset(PerlZStream *z) {
    int ret = inflateReset(&z->stream);
    if (ret == Z_OK) nst_z_post_init(z);
    return nst_z_status(ret);
}

/* ── _deflateParams / deflateTune / set_Append ───────────────────────────── */

/* flushParams: run deflateParams until it stops asking for more output space,
   stashing the produced bytes for the next deflate/flush to prepend. */
static int nst_z_flush_params(PerlZStream *z) {
    int ret;
    long long total = z->dp_outlen;
    unsigned char *output = z->dp_out;
    for (;;) {
        long long ncap = total + z->bufsize;
        unsigned char *nb = realloc(output, (size_t)ncap + 1);
        if (!nb) { free(output); z->dp_out = NULL; z->dp_outlen = 0; return Z_MEM_ERROR; }
        output = nb;
        z->stream.next_in = NULL;
        z->stream.avail_in = 0;
        z->stream.next_out = output + total;
        z->stream.avail_out = (uInt)z->bufsize;
        ret = deflateParams(&z->stream, z->Level, z->Strategy);
        if (ret == Z_STREAM_ERROR) {
            free(output); z->dp_out = NULL; z->dp_outlen = 0;
            return ret;
        }
        total += z->bufsize - (long long)z->stream.avail_out;
        if (ret != Z_BUF_ERROR) break;
    }
    z->dp_out = output;
    z->dp_outlen = total;
    return ret;
}

static PerlValue *nst_z_deflate_params(PerlZStream *z, PerlArray *args) {
    int flags    = (args && args->len > 0) ? (int)perl_to_int(args->elems[0]) : 0;
    int level    = (args && args->len > 1) ? (int)perl_to_int(args->elems[1]) : z->Level;
    int strategy = (args && args->len > 2) ? (int)perl_to_int(args->elems[2]) : z->Strategy;
    long long bufsize = (args && args->len > 3) ? perl_to_int(args->elems[3]) : z->bufsize;
    int changed = 0;
    int ret;
    if ((flags & 1) && level != z->Level)    { z->Level = level;    changed = 1; }
    if ((flags & 2) && strategy != z->Strategy) { z->Strategy = strategy; changed = 1; }
    if (flags & 4) z->bufsize = bufsize;
    ret = changed ? nst_z_flush_params(z) : Z_OK;
    return nst_z_status(ret);
}

static PerlValue *nst_z_deflate_tune(PerlZStream *z, PerlArray *args) {
    int gl = (args && args->len > 0) ? (int)perl_to_int(args->elems[0]) : 0;
    int ml = (args && args->len > 1) ? (int)perl_to_int(args->elems[1]) : 0;
    int nl = (args && args->len > 2) ? (int)perl_to_int(args->elems[2]) : 0;
    int mc = (args && args->len > 3) ? (int)perl_to_int(args->elems[3]) : 0;
    return perl_alloc_int((long long)deflateTune(&z->stream, gl, ml, nl, mc));
}

static PerlValue *nst_z_set_append(PerlZStream *z, PerlArray *args) {
    int mode = (args && args->len > 0) ? nst_truth(args->elems[0]) : 0;
    int old = (z->flags & ZLIB_FLAG_APPEND) ? 1 : 0;
    if (mode) z->flags |= ZLIB_FLAG_APPEND;
    else      z->flags &= ~ZLIB_FLAG_APPEND;
    return perl_alloc_bool(old);
}

/* ── the dispatcher ──────────────────────────────────────────────────────── */

static PerlValue *nst_zlib_dispatch(PerlValue *obj, const char *method,
                                    PerlArray *args) {
    PerlZStream *z;
    const char *cls = NULL;

    if (!method) return NULL;

    /* ── stream method: obj is a blessed XS_PTR stream object ── */
    if (obj && obj->tag == PERL_XS_PTR) {
        z = nst_zs(obj);
        if (!z) return NULL;
        /* Methods the .pm owns, or that clean up via the free hook — return
           NULL so the compiled sub (or the free hook) handles them. */
        if (!strcmp(method, "DESTROY") ||
            !strcmp(method, "STORABLE_freeze") ||
            !strcmp(method, "STORABLE_thaw") ||
            !strcmp(method, "deflateParams") ||        /* .pm wrapper */
            !strcmp(method, "DispStream"))
            return NULL;
        /* inflateScanStream: the .pm owns inflate (which delegates to the
           unimplemented scan); scan/getEndOffset/createDeflateStream are out
           of scope here. */
        if (obj->blessed_class &&
            strstr(obj->blessed_class, "inflateScanStream") != NULL) {
            if (!strcmp(method, "inflate") || !strcmp(method, "scan") ||
                !strcmp(method, "getEndOffset") ||
                !strcmp(method, "createDeflateStream"))
                return NULL;
        }
        if (!strcmp(method, "deflate"))      return nst_z_deflate(z, args);
        if (!strcmp(method, "inflate"))      return nst_z_inflate(z, args);
        if (!strcmp(method, "flush"))        return nst_z_flush(z, args);
        if (!strcmp(method, "inflateSync"))  return nst_z_inflate_sync(z, args);
        if (!strcmp(method, "deflateReset")) return nst_z_deflate_reset(z);
        if (!strcmp(method, "inflateReset")) return nst_z_inflate_reset(z);
        if (!strcmp(method, "_deflateParams")) return nst_z_deflate_params(z, args);
        if (!strcmp(method, "deflateTune"))  return nst_z_deflate_tune(z, args);
        if (!strcmp(method, "set_Append"))   return nst_z_set_append(z, args);
        /* accessors */
        if (!strcmp(method, "status"))            return perl_alloc_int(z->last_error);
        if (!strcmp(method, "crc32"))             return perl_alloc_int((long long)z->crc32);
        if (!strcmp(method, "adler32"))           return perl_alloc_int((long long)z->adler32);
        if (!strcmp(method, "dict_adler"))        return perl_alloc_int((long long)z->dict_adler);
        if (!strcmp(method, "compressedBytes"))   return perl_alloc_int(z->compressedBytes);
        if (!strcmp(method, "uncompressedBytes")) return perl_alloc_int(z->uncompressedBytes);
        if (!strcmp(method, "total_in"))          return perl_alloc_int((long long)z->stream.total_in);
        if (!strcmp(method, "total_out"))         return perl_alloc_int((long long)z->stream.total_out);
        if (!strcmp(method, "inflateCount"))      return perl_alloc_int(z->bytesInflated);
        if (!strcmp(method, "get_Bufsize"))       return perl_alloc_int(z->bufsize);
        if (!strcmp(method, "get_Level"))         return perl_alloc_int(z->Level);
        if (!strcmp(method, "get_Strategy"))      return perl_alloc_int(z->Strategy);
        if (!strcmp(method, "msg"))
            return perl_alloc_string(z->stream.msg ? (char *)z->stream.msg : "");
        return NULL;
    }

    /* ── class-string / functional form ──
       A blessed object of some other class (e.g. the Parameters hash
       ParseParameters returns) owns all its methods in the .pm — return NULL
       so the compiled sub wins. Only a package-name string (or NULL) reaches
       the module logic below. */
    if (obj && obj->tag != PERL_STRING) return NULL;
    if (obj && obj->tag == PERL_STRING && obj->sval) cls = obj->sval;
    (void)cls;

    /* Methods the .pm owns on the class itself. */
    if (!strcmp(method, "new") || !strcmp(method, "import") ||
        !strcmp(method, "unimport") || !strcmp(method, "AUTOLOAD") ||
        !strcmp(method, "ParseParameters") ||
        !strcmp(method, "STORABLE_freeze") || !strcmp(method, "STORABLE_thaw"))
        return NULL;

    if (!strcmp(method, "constant"))
        return nst_z_constant_call(args && args->len ? args->elems[0]
                                                     : perl_alloc_undef());

    /* constructors */
    if (!strcmp(method, "_deflateInit"))     return nst_z_deflate_init(args);
    if (!strcmp(method, "_inflateInit"))     return nst_z_inflate_init(args, 0);
    if (!strcmp(method, "_inflateScanInit")) return nst_z_inflate_init(args, 1);

    /* module functions */
    if (!strcmp(method, "zlib_version"))      return perl_alloc_string(ZLIB_VERSION);
    if (!strcmp(method, "zlibng_version"))    return perl_alloc_string("");
    if (!strcmp(method, "is_zlib_native"))    return perl_alloc_bool(1);
    if (!strcmp(method, "is_zlibng_native"))  return perl_alloc_bool(0);
    if (!strcmp(method, "is_zlibng_compat"))  return perl_alloc_bool(0);
    if (!strcmp(method, "is_zlibng"))         return perl_alloc_bool(0);
    if (!strcmp(method, "ZLIB_VERNUM"))       return perl_alloc_int(ZLIB_VERNUM);
    if (!strcmp(method, "zlibCompileFlags"))
        return perl_alloc_int((long long)zlibCompileFlags());
    if (!strcmp(method, "ZLIBNG_VER_STATUS")) return perl_alloc_string("0");
    if (!strcmp(method, "crc32"))             return nst_z_crc32_fn(args);
    if (!strcmp(method, "adler32"))           return nst_z_adler32_fn(args);
    if (!strcmp(method, "crc32_combine")) {
        unsigned long c1 = (args && args->len > 0) ? (unsigned long)perl_to_int(args->elems[0]) : 0;
        unsigned long c2 = (args && args->len > 1) ? (unsigned long)perl_to_int(args->elems[1]) : 0;
        z_off_t l2 = (args && args->len > 2) ? (z_off_t)perl_to_int(args->elems[2]) : 0;
        return perl_alloc_int((long long)crc32_combine(c1, c2, l2));
    }
    if (!strcmp(method, "adler32_combine")) {
        unsigned long a1 = (args && args->len > 0) ? (unsigned long)perl_to_int(args->elems[0]) : 0;
        unsigned long a2 = (args && args->len > 1) ? (unsigned long)perl_to_int(args->elems[1]) : 0;
        z_off_t l2 = (args && args->len > 2) ? (z_off_t)perl_to_int(args->elems[2]) : 0;
        return perl_alloc_int((long long)adler32_combine(a1, a2, l2));
    }

    /* Z_* / MAX_* / ZLIB_* constants called directly as subs. */
    {
        PerlValue *cv = nst_z_constant_sub(method);
        if (cv) return cv;
    }

    return NULL;   /* not handled → user sub / normal error path */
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

/* Mojo::BaseUtil::class_to_path — join '.', join('/', split(/::|'/, $class)),
   'pm'.  "Foo::Bar" -> "Foo/Bar.pm", "FooBar" -> "FooBar.pm", the old-package
   separator ' is treated like ::. A valid class name never carries a leading
   or trailing separator (load_class's /^\w(?:[\w:']*\w)?$/ gate rejects those),
   so a plain separator -> '/' replacement matches perl's split for every real
   input. Was listed as a Mojo::Util export but never implemented, so it fell
   through to undef and broke every caller that builds a module path from a
   class name (Mojo::Loader::load_class's "Can't locate .. in \@INC" check). */
static PerlValue *util_class_to_path_pv(PerlValue *v) {
    long long n = 0;
    char *s = util_dup_s(v, &n);
    size_t need = (size_t)n + 8;   /* "::"(2) -> "/"(1) only shortens; ".pm" adds 3 */
    char *out = malloc(need);
    size_t o = 0;
    size_t i = 0;
    while (i < (size_t)n) {
        if (s[i] == '\'') { out[o++] = '/'; i++; }
        else if (s[i] == ':' && i + 1 < (size_t)n && s[i+1] == ':') { out[o++] = '/'; i += 2; }
        else out[o++] = s[i++];
    }
    out[o++] = '.'; out[o++] = 'p'; out[o++] = 'm';
    PerlValue *r = perl_alloc_string_len(out, (long long)o);
    free(out);
    free(s);
    return r;
}

/* D344: a hash entry's key as a PerlValue, mirroring runtime.c's static
   hash_key_pv (wide/Latin-1 flags). _options only ever sees option-name
   keys, but the flags must survive for a byte-identical result. */
static PerlValue *util_entry_key_pv(const PerlHashEntry *e) {
    const char *k = e->key ? e->key : "";
    PerlValue *r = perl_alloc_string(k);
    if (e->wide) r->flags |= PV_FLAG_UTF8;
    return r;
}

/* D344: Mojo::Util::_options — the option-list normalizer used by
   Mojolicious::Routes::Route::to (`my ($shortcut, %defaults) =
   Mojo::Util::_options(@_)`, where the CODE-ref action lives in
   %defaults{cb}) and Routes::Match::new. Real body:

       return ref $_[0] eq 'HASH' ? (undef, %{shift()}) : @_ if @_ == 1;
       return shift, @_ if @_ % 2;
       return ref $_[1] eq 'HASH' ? (shift, %{shift()}) : (undef, @_);

   Returns a NEW PerlArray* (caller frees): the option name (or undef)
   first, then the key/value pairs. perl_array_push clones each element,
   so the source args and hash keep their own shares; a hashref value
   clones as a share of the same PerlHash, so the route's `cb` CODE ref
   survives the copy intact. Without this, Route::to saw an empty
   %defaults, `cb` never reached the pattern's defaults, the match stack
   field had no `cb`, and every inline route fell through to _render →
   "Template not found" instead of running the action. */
PerlArray *perl_util_options_list(PerlArray *args) {
    PerlArray *out = perl_array_new();
    long long n = args ? args->len : 0;
    PerlValue *e0 = (n > 0) ? args->elems[0] : NULL;
    PerlValue *e1 = (n > 1) ? args->elems[1] : NULL;
    int e0_hash = (e0 && e0->tag == PERL_REF_HASH && e0->pval);
    int e1_hash = (e1 && e1->tag == PERL_REF_HASH && e1->pval);

    /* one arg: a hashref spreads to (undef, %hash), anything else is the list */
    if (n == 1) {
        if (e0_hash) {
            perl_array_push(out, perl_alloc_undef());
            PerlHash *h = (PerlHash *)e0->pval;
            for (int b = 0; b < PERL_HASH_BUCKETS; b++)
                for (PerlHashEntry *en = h->buckets[b]; en; en = en->next) {
                    perl_array_push(out, util_entry_key_pv(en));
                    perl_array_push(out, en->val);
                }
        } else {
            for (long long i = 0; i < n; i++) perl_array_push(out, args->elems[i]);
        }
        return out;
    }
    /* odd count: `shift, @_` — the list unchanged */
    if (n % 2) {
        for (long long i = 0; i < n; i++) perl_array_push(out, args->elems[i]);
        return out;
    }
    /* even count: (name, %hash) when the second arg is a hashref, else
       (undef, @all) */
    if (e1_hash) {
        perl_array_push(out, args->elems[0]);
        PerlHash *h = (PerlHash *)e1->pval;
        for (int b = 0; b < PERL_HASH_BUCKETS; b++)
            for (PerlHashEntry *en = h->buckets[b]; en; en = en->next) {
                perl_array_push(out, util_entry_key_pv(en));
                perl_array_push(out, en->val);
            }
    } else {
        perl_array_push(out, perl_alloc_undef());
        for (long long i = 0; i < n; i++) perl_array_push(out, args->elems[i]);
    }
    return out;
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
    if (strcmp(bare, "class_to_path") == 0)   return util_class_to_path_pv(a0);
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

    /* Mojo::Util::steady_time / MONOTONIC (D335): the reactor's monotonic
       clock. Real Mojo::Util computes MONOTONIC = !!clock_gettime(CLOCK_MONOTONIC)
       (always true on Linux) and steady_time = clock_gettime(CLOCK_MONOTONIC)
       in that case. perlc treats Mojo::Util as a native module, so the .pm's
       monkey_patch never runs and these two names would otherwise fall through
       to undef — breaking every Mojo::Reactor/IOLoop/Server timer deadline. */
    if (strcmp(bare, "MONOTONIC") == 0) {
        PerlValue *t = perl_hires_clock_gettime(perl_hires_clock_monotonic());
        return (t && t->tag != PERL_UNDEF) ? perl_alloc_int(1)
                                           : perl_alloc_string_len("", 0);
    }
    if (strcmp(bare, "steady_time") == 0)
        return perl_hires_clock_gettime(perl_hires_clock_monotonic());

    /* Mojo::Util::_stash($name, $object, ...) — the stash accessor every
       Mojolicious controller/app delegates to (Controller::stash is
       `Mojo::Util::_stash(stash => @_)`). Real perl's body:

           my ($name, $object) = (shift, shift);
           return $object->{$name} //= {}                      unless @_;
           return $object->{$name}{$_[0]}                      unless @_ > 1 || ref $_[0];
           my $values = ref $_[0] ? $_[0] : {@_};
           @{$object->{$name}}{keys %$values} = values %$values;
           return $object;

       $object is the blessed invocant (a controller/app: a blessed hash);
       the stash lives in $object->{$name} ("stash"). Returns are BORROWED:
       the compiled-sub return epilogue clones (a container ref clones as a
       share of the same PerlHash, so `$c->stash->{x}=1` and the hashref form
       of the set both reach the real stash). The set path mutates the real
       stash in place and returns the invocant; a hashref first arg sets from
       that hash, otherwise the remaining args are key/value pairs (an odd
       tail stores undef, like {@_}). A non-hash $object yields undef rather
       than perl's croak — _stash is internal, and lenient keeps a weird
       invocant from taking the process down. */
    if (strcmp(bare, "_stash") == 0) {
        PerlValue *obj = a1;
        PerlHash *outer = (obj && obj->tag == PERL_REF_HASH && obj->pval)
                              ? (PerlHash *)obj->pval : NULL;
        if (!outer) return perl_alloc_undef();
        /* Guarantee $object->{$name} is a hash ref (perl's element access
           autovivifies on every path below). */
        PerlHash *inner = perl_hash_autoviv_hash_sv(outer, a0);
        if (!inner) return perl_alloc_undef();
        long long nrest = (args && args->len > 2) ? args->len - 2 : 0;

        if (nrest == 0)
            /* hash: the stash cell itself ($object->{$name} //= {}) */
            return perl_hash_get_sv_ref(outer, a0);

        if (nrest == 1 && args->elems[2]->tag < PERL_REF_SCALAR)
            /* get: $object->{$name}{$_[0]} */
            return perl_hash_get_sv_ref(inner, args->elems[2]);

        if (args->elems[2]->tag == PERL_REF_HASH && args->elems[2]->pval) {
            /* set from a hashref: copy every key/value into the stash */
            PerlHash *vals = (PerlHash *)args->elems[2]->pval;
            if (vals->tie == NULL && vals->mu == NULL) {
                for (int b = 0; b < PERL_HASH_BUCKETS; b++)
                    for (PerlHashEntry *e = vals->buckets[b]; e; e = e->next)
                        perl_hash_set_str(inner, e->key, e->val);
            } else {
                /* tied/shared values hash: go through the key API */
                for (int b = 0; b < PERL_HASH_BUCKETS; b++)
                    for (PerlHashEntry *e = vals->buckets[b]; e; e = e->next) {
                        PerlValue *kv = perl_alloc_string(e->key);
                        perl_hash_set_sv(inner, kv, e->val);
                        perl_free(kv);
                    }
            }
            return obj;
        }
        /* set from key/value pairs ({@_}) */
        for (long long i = 0; i < nrest; i += 2) {
            PerlValue *v;
            if (i + 1 < nrest) {
                v = args->elems[3 + i];   /* the value: key at 2+i, value at 3+i */
            } else {
                v = perl_alloc_undef();   /* odd tail: the last key gets undef */
            }
            perl_hash_set_sv(inner, args->elems[2 + i], v);
            if (i + 1 >= nrest) perl_free(v);
        }
        return obj;
    }

    /* D344: _options in scalar context — perl yields the list's last
       element. The list-context form is intercepted in codegen's
       emitArrayPtr (perl_util_options_list returns the whole list). */
    if (strcmp(bare, "_options") == 0) {
        PerlArray *l = perl_util_options_list(args);
        PerlValue *r = (l && l->len > 0) ? perl_clone(l->elems[l->len - 1])
                                         : perl_alloc_undef();
        perl_array_free(l);
        return r;
    }

    /* D328: Mojo::Util::_readable($timeout_ms, $fd). Real body:
       `!!(IO::Poll::_poll(@_[0, 1], my $m = POLLIN | POLLPRI) > 0)` —
       POLLIN(1)|POLLPRI(2) = 3. Mojo::IOLoop::Stream::is_readable and
       Mojo::Server::Prefork::_wait (the master's heartbeat loop) call
       this; the old fall-through returned undef, so _wait's `return
       unless _readable(...)` bailed every pass and the master never saw
       a heartbeat. The revents write-back lands on throwaway clones
       (perl_array_push clones), which is all _readable needs. */
    if (strcmp(bare, "_readable") == 0) {
        PerlArray *pargs = perl_array_new();
        perl_array_push(pargs, a0);   /* timeout, ms */
        perl_array_push(pargs, a1);   /* fd */
        perl_array_push(pargs, perl_alloc_int(3));
        PerlValue *n = perl_io_poll(pargs);
        perl_array_free(pargs);
        long long ready = n ? perl_to_int(n) : -1;
        perl_free(n);
        return perl_alloc_bool(ready > 0 ? 1 : 0);
    }

    return perl_alloc_undef();
}
