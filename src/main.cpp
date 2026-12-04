/* === BUILD FIX: pull in every standard header we use, in full, at the
   very start of the TU.  This guarantees complete definitions for
   std::string, std::vector, std::ifstream, iterators etc. before any
   project header that might transitively pull LLVM headers.

   The LLVM 18 Orc/ADT headers on this clang-18 + gcc-16 libstdc++ host
   otherwise leave __gnu_cxx::__normal_iterator incomplete for containers.
*/
#include <cstddef>
#include <cstdint>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdarg>

#include <string>
#include <vector>
#include <memory>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <iterator>
#include <utility>
#include <functional>
#include <array>
#include <deque>
#include <list>
#include <queue>
#include <stack>
#include <bitset>
#include <limits>
#include <sstream>
#include <iostream>
#include <fstream>
#include <iomanip>
#include <type_traits>
#include <new>
#include <exception>
#include <stdexcept>

#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>
#include <sys/wait.h>

#include "lexer.h"
#include "parser.h"
#include "codegen.h"   /* real CodeGen - now safe because we build with g++ + force_complete_std.h */
#include "runtime.h"
#include "llvm_early_init.h"

static std::string readFile(const std::string &path) {
    std::ifstream f(path);
    if (!f) return "";
    std::ostringstream buf; buf << f.rdbuf();
    return buf.str();
}

/* D113: extra module search directories from -I, PERL5LIB, and
   `use lib "...";` — previously none of these were honored at all;
   the module search path was a fixed relative-directory list. Populated
   once at startup (-I, PERL5LIB) and grown as `use lib` statements are
   seen while scanning the main script and any inlined modules.
   Front-of-list order matches Perl's own @INC semantics (most recently
   added `use lib` / earliest -I wins). */
static std::vector<std::string> g_extraLibDirs;

/* D261: compile-time use/require searches the same host @INC tail as
   runtime require (D254). -I, PERL5LIB, script dir, and lib/ stay in
   front. Empty vendor* values are skipped. */
static void appendHostIncDirs(std::vector<std::string> &dirs) {
    static const char *keys[] = {
        "sitearch", "sitelib", "vendorarch", "vendorlib", "archlib", "privlib", nullptr
    };
    for (const char *k : keys) {
        const char *v = perl_config_lookup(k);
        if (!v || !v[0] || v[0] == ' ') continue;
        bool already = false;
        for (auto &d : dirs) if (d == v) { already = true; break; }
        if (!already) dirs.emplace_back(v);
    }
}

static std::string dirOf(const std::string &path) {
    auto p = path.rfind('/');
    return p == std::string::npos ? "." : path.substr(0, p);
}

static void fnvMix(uint64_t &h, const char *p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        h ^= (unsigned char)p[i];
        h *= 0x100000001b3ULL;
    }
}

static void fnvMixStr(uint64_t &h, const std::string &s) {
    fnvMix(h, s.data(), s.size());
    unsigned char sep = 0x1f;
    fnvMix(h, (const char *)&sep, 1);
}

/* Content of `path` plus every quoted #include reachable from it.
   Angle-bracket headers are the system toolchain; clang's own version
   string is mixed into the asset recipe instead. A new quoted include
   is picked up from the source text, so the key tracks the TU without
   a hand-maintained file list. */
static void hashTranslationUnit(const std::string &path, uint64_t &h,
                                std::unordered_set<std::string> &seen) {
    if (!seen.insert(path).second) return;
    std::string text = readFile(path);
    fnvMixStr(h, path);
    fnvMixStr(h, text);
    std::string dir = dirOf(path);
    size_t i = 0;
    while (i < text.size()) {
        size_t eol = text.find('\n', i);
        if (eol == std::string::npos) eol = text.size();
        std::string line = text.substr(i, eol - i);
        i = (eol < text.size()) ? eol + 1 : text.size();
        size_t p = 0;
        while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) p++;
        if (p >= line.size() || line[p] != '#') continue;
        ++p;
        while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) p++;
        if (line.compare(p, 7, "include") != 0) continue;
        p += 7;
        while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) p++;
        if (p >= line.size() || line[p] != '"') continue;
        ++p;
        size_t q = line.find('"', p);
        if (q == std::string::npos) continue;
        std::string inc = line.substr(p, q - p);
        if (inc.empty()) continue;
        std::string resolved = (!inc.empty() && inc[0] == '/') ? inc : dir + "/" + inc;
        hashTranslationUnit(resolved, h, seen);
    }
}

static const std::string &clang22VersionStamp() {
    static std::string v;
    static bool done = false;
    if (done) return v;
    done = true;
    FILE *fp = popen("clang-22 --version 2>/dev/null", "r");
    if (!fp) {
        v = "clang-22";
        return v;
    }
    char buf[512];
    while (fgets(buf, sizeof buf, fp)) v += buf;
    pclose(fp);
    if (v.empty()) v = "clang-22";
    return v;
}

/* Extract qw(...) word list from token stream starting after current position.
   Advances *pos past the closing ')'.  Returns list of words. */
/* D127: a qw()/list export or import name may carry a leading & (or *)
   sigil — an old-style "this is definitely a sub" marker Perl allows in
   export lists, e.g. real Pod::Usage.pm's `our @EXPORT = qw(&pod2usage);`
   — which is never part of the actual symbol name. Strip it so stored
   export names and explicit import-list names compare equal to the
   bareword form callers/importers actually use (`pod2usage`, not
   `&pod2usage`). */
static std::string stripExportSigil(const std::string &w) {
    if (!w.empty() && (w[0] == '&' || w[0] == '*')) return w.substr(1);
    return w;
}

static std::vector<std::string> extractQw(
        const std::vector<Token> &toks, size_t pos, size_t end)
{
    std::vector<std::string> words;
    /* look for QWORDS token or bare LPAREN IDENT... RPAREN */
    while (pos < end) {
        if (toks[pos].kind == TK::QWORDS) {
            /* text is space-separated words */
            std::istringstream ss(toks[pos].text);
            std::string w; while (ss >> w) words.push_back(stripExportSigil(w));
            return words;
        }
        if (toks[pos].kind == TK::LPAREN) {
            pos++;
            while (pos < end && toks[pos].kind != TK::RPAREN) {
                if (toks[pos].kind == TK::IDENT || toks[pos].kind == TK::STRING) {
                    std::string w = stripExportSigil(toks[pos].text);
                    if (!w.empty() && w[0] == '\x01') w = w.substr(1);
                    if (w.size() >= 2 &&
                        ((w.front() == '\'' && w.back() == '\'') ||
                         (w.front() == '"' && w.back() == '"')))
                        w = w.substr(1, w.size() - 2);
                    words.push_back(w);
                }
                pos++;
            }
            return words;
        }
        if (toks[pos].kind == TK::IDENT || toks[pos].kind == TK::STRING) {
            std::string w = stripExportSigil(toks[pos].text);
            if (!w.empty() && w[0] == '\x01') w = w.substr(1);
            if (w.size() >= 2 &&
                ((w.front() == '\'' && w.back() == '\'') ||
                 (w.front() == '"' && w.back() == '"')))
                w = w.substr(1, w.size() - 2);
            words.push_back(w);
            return words;  /* single unparenthesised name */
        }
        pos++;
    }
    return words;
}

/* Install missing Perl modules using cpanm into a local lib/ directory.
   Returns true if all modules were successfully installed or were already present. */
static bool installMissingModules(const std::vector<Token> &tokens,
                                  const std::string &baseDir)
{
    static const std::set<std::string> PRAGMAS = {
        "strict","warnings","feature","parent","base","locale",
        "Config",
        "Exporter","Carp","POSIX","Scalar::Util",
        "List::Util","Data::Dumper","overload",
        "constant",
        "Math::BigInt","Math::BigInt::GMP","Math::BigFloat",
        "Math::BigRat","bignum","bigint","Math::BigInt::Calc",
        "File::Copy","File::Path","File::Find","File::Temp","Text::Wrap",
        "Storable","JSON::PP","JSON","Cpanel::JSON::XS","Time::Piece","Time::Seconds",
        "Text::CSV","Text::CSV_PP","Text::CSV_XS","Hash::Util",
        "Try::Tiny","List::MoreUtils","Term::ANSIColor","Encode",
        "Pod::Usage",
        "FindBin","Symbol","IPC::Open2","IPC::Open3",
        "IO::Handle","IO::File","IO::Socket","IO::Socket::INET","IO::Socket::IP",
        "Socket","MIME::Base64","Digest::MD5","Digest::SHA",
        "Getopt::Std","Text::ParseWords","File::Compare","File::stat",
        "English","if","experimental","PerlIO","PerlIO::scalar",
        "HTTP::Tiny","version","autodie",
        "Term::ReadLine","CGI","MIME::QuotedPrint","Digest","Text::Tabs",
        "FileHandle","IO::Seekable","IO::Pipe","IO::Select","IO::Socket::UNIX",
        "SelectSaver","Fatal","open","Test::More",
    };

    std::set<std::string> modulesToInstall;
    std::vector<std::string> searchDirs = {
        baseDir, baseDir + "/lib", "lib", "lib/lib/perl5", "."
    };
    searchDirs.insert(searchDirs.begin(),
                      g_extraLibDirs.begin(), g_extraLibDirs.end());
    appendHostIncDirs(searchDirs);

    /* Scan for use statements */
    for (size_t i = 0; i + 1 < tokens.size(); ++i) {
        if (tokens[i].kind == TK::KW_USE && tokens[i+1].kind == TK::IDENT) {
            std::string modName = tokens[i+1].text;
            if (PRAGMAS.count(modName)) continue;

            /* Check if module already exists in search path */
            bool found = false;
            std::string modPath = modName;
            for (char &c : modPath) if (c == ':') c = '/';
            while (modPath.find("//") != std::string::npos)
                modPath.replace(modPath.find("//"), 2, "/");
            modPath += ".pm";

            for (const auto &dir : searchDirs) {
                std::string fullPath = dir + "/" + modPath;
                if (access(fullPath.c_str(), R_OK) == 0) {
                    found = true;
                    break;
                }
            }

            if (!found) {
                modulesToInstall.insert(modName);
            }
        }
    }

    if (modulesToInstall.empty()) {
        std::cout << "All Perl modules are already available.\n";
        return true;
    }

    std::cout << "Installing " << modulesToInstall.size()
              << " missing Perl module(s) using cpanm...\n";

    /* Create lib directory if it doesn't exist */
    std::string libDir = "lib";
    if (access(libDir.c_str(), F_OK) != 0) {
        if (system("mkdir -p lib") != 0) {
            std::cerr << "Failed to create lib/ directory\n";
            return false;
        }
    }

    /* Install each missing module */
    for (const auto &mod : modulesToInstall) {
        std::cout << "  Installing " << mod << "...\n";
        std::string cmd = "cpanm --quiet --notest --local-lib lib " + mod;
        int rc = system(cmd.c_str());
        if (rc != 0) {
            std::cerr << "Failed to install module: " << mod << "\n";
            std::cerr << "You may need to install cpanm first: sudo apt install cpanminus\n";
            return false;
        }
    }

    std::cout << "All modules installed successfully to lib/\n";
    return true;
}

/* Scan module tokens for  our @EXPORT = qw(...)  and  our @EXPORT_OK = qw(...)
   — plus (D122) the older `use vars qw(@EXPORT_OK); @EXPORT_OK = qw(...)`
   style real core modules still use (e.g. File::Path.pm ships this way,
   unmodified, with every Perl 5 install): a bare `@EXPORT[_OK] = ...`
   assignment with no `our` prefix at all, because the array was already
   declared via `use vars` rather than `our`. `our` is optional here for
   exactly that reason — this function doesn't track scope/declarations
   either way (an `our`-prefixed match anywhere in the token stream was
   already accepted regardless of nesting before this fix; the `use
   vars`-declared form is accepted the same way, for consistency).
   Returns map "EXPORT" → [names] and "EXPORT_OK" → [names]. */
static std::map<std::string, std::vector<std::string>>
scanExports(const std::vector<Token> &toks)
{
    std::map<std::string, std::vector<std::string>> result;
    for (size_t i = 0; i + 2 < toks.size(); i++) {
        /* pattern: [our] @EXPORT[_OK] = qw(...) */
        size_t base = i;
        if (toks[base].kind == TK::KW_OUR) base++;
        if (base >= toks.size() || toks[base].kind != TK::ARRAY) continue;
        if (base + 1 >= toks.size()) continue;
        std::string arrName = toks[base + 1].text;
        if (arrName != "EXPORT" && arrName != "EXPORT_OK") continue;
        /* find = */
        size_t j = base + 2;
        while (j < toks.size() && toks[j].kind != TK::ASSIGN && toks[j].kind != TK::SEMI) j++;
        if (j >= toks.size() || toks[j].kind != TK::ASSIGN) continue;
        j++;
        /* find semicolon as end bound */
        size_t end = j;
        while (end < toks.size() && toks[end].kind != TK::SEMI) end++;
        result[arrName] = extractQw(toks, j, end);
    }
    /* Exporter mechanism, phase 1b: %EXPORT_TAGS = (tag => [...], ...).
       Real modules (Pod::Usage, File::Path, ...) declare tag → ref-array
       of names; importers then `use Module qw(:tag)` and Exporter's
       import() expands the tag to that list. Stored under "TAG:<name>"
       keys so the :tag/:all expansion in inlineModules() can find them.
       Values seen in the wild: qw(...), ['...'], ["..."], \@EXPORT_OK,
       and mixed lists. Handles all of them. */
    for (size_t i = 0; i + 2 < toks.size(); i++) {
        size_t base = i;
        if (toks[base].kind == TK::KW_OUR) base++;
        if (base >= toks.size() || toks[base].kind != TK::HASH) continue;
        if (base + 1 >= toks.size()) continue;
        std::string hashName = toks[base + 1].text;
        if (hashName != "EXPORT_TAGS") continue;
        size_t j = base + 2;
        while (j < toks.size() && toks[j].kind != TK::ASSIGN && toks[j].kind != TK::SEMI) j++;
        if (j >= toks.size() || toks[j].kind != TK::ASSIGN) continue;
        j++;
        size_t end = j;
        while (end < toks.size() && toks[end].kind != TK::SEMI) end++;
        /* walk the (tag => LIST, ...) pairs; lists may be qw(...),
           [ ... ], ( ... ) nested, or \@EXPORT_OK-style (skipped — a
           bareword-ref value's names can't be known here; the :all
           expansion handles the common \@EXPORT_OK tag). */
        size_t p = j;
        /* values may reference the scanned export arrays by name:
           `\@EXPORT_OK`, `[@EXPORT_OK]`, `\@EXPORT`. Resolve those AFTER
           the array-scan pass (it runs fully first, above), since only
           then are @EXPORT/@EXPORT_OK known. */
        auto resolveNames = [&](size_t from, size_t end,
                                std::vector<std::string> &out) {
            while (from < end) {
                if (toks[from].kind == TK::QWORDS) {
                    std::istringstream ss(toks[from].text);
                    std::string w;
                    while (ss >> w) out.push_back(stripExportSigil(w));
                } else if (toks[from].kind == TK::BACKSLASH ||
                       toks[from].kind == TK::LBRACKET) {
                    /* \@ARR / [@ARR] / ["a","b"] forms: scan to the
                       matching closer, collecting bareword/STRING names,
                       and resolving a bare EXPORT_OK/EXPORT array ref to
                       the already-scanned array's contents */
                    std::vector<std::string> collected;
                    from++;
                    int depth = 1;
                    while (from < end && depth > 0) {
                        if (toks[from].text == "[" &&
                            toks[from].kind == TK::LBRACKET) depth++;
                        if (toks[from].text == "]" &&
                            toks[from].kind == TK::RBRACKET) {
                            depth--;
                            if (depth == 0) { from++; break; }
                        }
                        if (depth == 1) {
                            if (toks[from].kind == TK::ARRAY &&
                                from + 1 < end && toks[from + 1].kind == TK::IDENT) {
                                /* @EXPORT/@EXPORT_OK lexes as ARRAY("@") + IDENT
                                   — resolve EACH reference immediately (not just
                                   the last one), so [@EXPORT, @EXPORT_OK] pulls
                                   in both arrays' contents. */
                                std::string curRef = toks[from + 1].text;
                                from++;
                                auto it = result.find(curRef);
                                if (it != result.end())
                                    out.insert(out.end(), it->second.begin(), it->second.end());
                            } else if (toks[from].kind == TK::IDENT ||
                                       toks[from].kind == TK::STRING ||
                                       toks[from].kind == TK::QWORDS) {
                                if (toks[from].kind == TK::QWORDS) {
                                    std::istringstream ss(toks[from].text);
                                    std::string w;
                                    while (ss >> w) collected.push_back(stripExportSigil(w));
                                } else {
                                    collected.push_back(stripExportSigil(toks[from].text));
                                }
                            }
                        }
                        from++;
                    }
                    if (!collected.empty()) {
                        out.insert(out.end(), collected.begin(), collected.end());
                    }
                    return; /* one list value per tag */
                } else if (toks[from].kind == TK::IDENT ||
                           toks[from].kind == TK::STRING) {
                    out.push_back(stripExportSigil(toks[from].text));
                    from++;
                } else {
                    from++;
                }
            }
        };
        while (p < end) {
            /* key: bareword (IDENT or KW_* with text — D136 makes
               `all =>` parse as a string key now) */
            if (toks[p].text.empty() ||
                toks[p].kind == TK::FATARROW || toks[p].kind == TK::COMMA ||
                toks[p].kind == TK::LPAREN || toks[p].kind == TK::RPAREN ||
                toks[p].kind == TK::LBRACKET || toks[p].kind == TK::RBRACKET ||
                toks[p].kind == TK::SEMI || toks[p].kind == TK::EOF_TOK) {
                p++;
                continue;
            }
            std::string tagName = toks[p].text;
            p++;
            if (p >= end || toks[p].kind != TK::FATARROW) continue;
            p++;
            /* value: collect names. A value that references a scanned
               export array by name (\@EXPORT_OK / [@EXPORT_OK]) resolves
               to that array's already-scanned contents (the array pass
               above runs to completion first). */
            std::vector<std::string> names;
            resolveNames(p, end, names);
            while (p < end && toks[p].kind != TK::COMMA) p++;
            result["TAG:" + tagName] = names;
            if (p < end && toks[p].kind == TK::COMMA) p++;
        }
    }
    return result;
}

/* ── use if / use unless condition folding ───────────────────────────
   perlc constant-folds a `use if`/`use unless` condition so the whole
   statement can be dropped at compile time when the module is not
   needed. Only a pragmatic subset of Perl's expression language is
   folded — numeric / float / string literals, the special scalars
   `$]` (perl version) and `$^O` (platform name, → "linux"), numeric
   arithmetic (+ - * /), string/number comparisons, boolean && / || /
   !, `do { ... }` blocks (whose trailing expression is the value), and
   `defined &Sub`. Anything else is left unfolded.

   This intentionally lives here (not in codegen) because the `use`
   import decision must be made during the token pass, before the
   module body is inlined.  The version ("5.044000") mirrors the value
   runtime.c hardcodes for perl_get_perl_version(), so a folded `"$]"`
   comparison agrees with the runtime value perlc would otherwise emit. */
struct FoldScalar {
    bool ok = false;        // could fold to a concrete value
    bool isUndef = false;   // folded to undef (e.g. unknown scalar)
    bool numeric = false;   // value is numeric
    double num = 0.0;       // numeric value (valid when numeric)
    std::string str;        // string value
    bool isTruthy() const {
        if (isUndef) return false;
        if (numeric) return num != 0.0;
        return !str.empty() && str != "0";
    }
};

struct CondFolder {
    const std::vector<Token> *T = nullptr;
    size_t p = 0;
    size_t end = 0;
    std::function<bool(const std::string &)> isDefined = nullptr;

    FoldScalar eval() { return evalOr(); }

    void skipWs() {
        while (p < end && (*T)[p].kind == TK::NEWLINE) p++;
    }
    bool accept(TK k) { skipWs(); if (p < end && (*T)[p].kind == k) { p++; return true; } return false; }

    FoldScalar num(double v) { FoldScalar f; f.ok = true; f.numeric = true; f.num = v; return f; }
    FoldScalar sstr(const std::string &s) { FoldScalar f; f.ok = true; f.str = s; return f; }

    static double toDouble(const std::string &s) {
        return s.empty() ? 0.0 : strtod(s.c_str(), nullptr);
    }

    /* || */ FoldScalar evalOr() {
        FoldScalar l = evalAnd(); skipWs();
        while (p < end && (*T)[p].kind == TK::OR2) {
            p++; FoldScalar r = evalAnd(); skipWs();
            if (!l.ok || !r.ok) return {};
            l.num = (l.isTruthy() || r.isTruthy()) ? 1.0 : 0.0;
            l.numeric = true; l.str.clear();
        }
        return l;
    }
    /* && */ FoldScalar evalAnd() {
        FoldScalar l = evalBitOr(); skipWs();
        while (p < end && (*T)[p].kind == TK::AND2) {
            p++; FoldScalar r = evalBitOr(); skipWs();
            if (!l.ok || !r.ok) return {};
            l.num = (l.isTruthy() && r.isTruthy()) ? 1.0 : 0.0;
            l.numeric = true; l.str.clear();
        }
        return l;
    }
    /* | */ FoldScalar evalBitOr() {
        FoldScalar l = evalBitXor(); skipWs();
        while (p < end && (*T)[p].kind == TK::OR) {
            p++; FoldScalar r = evalBitXor(); skipWs();
            if (!l.ok || !r.ok) return {};
            long long a = (long long)l.num, b = (long long)r.num;
            return num((double)(a | b));
        }
        return l;
    }
    /* ^ */ FoldScalar evalBitXor() {
        FoldScalar l = evalBitAnd(); skipWs();
        while (p < end && (*T)[p].kind == TK::CARET) {
            p++; FoldScalar r = evalBitAnd(); skipWs();
            if (!l.ok || !r.ok) return {};
            long long a = (long long)l.num, b = (long long)r.num;
            return num((double)(a ^ b));
        }
        return l;
    }
    /* & (bitwise) */ FoldScalar evalBitAnd() {
        FoldScalar l = evalEquality(); skipWs();
        while (p < end && (*T)[p].kind == TK::AND) {
            p++; FoldScalar r = evalEquality(); skipWs();
            if (!l.ok || !r.ok) return {};
            long long a = (long long)l.num, b = (long long)r.num;
            return num((double)(a & b));
        }
        return l;
    }
    /* == != */ FoldScalar evalEquality() {
        FoldScalar l = evalRelational(); skipWs();
        while (p < end && ((*T)[p].kind == TK::EQ || (*T)[p].kind == TK::NE)) {
            p++; FoldScalar r = evalRelational(); skipWs();
            if (!l.ok || !r.ok) return {};
            bool t = l.num == r.num;
            if ((*T)[p - 1].kind == TK::NE) t = !t;
            return num(t ? 1.0 : 0.0);
        }
        return l;
    }
    /* < > <= >= <=> eq ne lt gt le ge */ FoldScalar evalRelational() {
        FoldScalar l = evalShift(); skipWs();
        while (p < end) {
            TK k = (*T)[p].kind;
            if (k < TK::LT || k > TK::STR_GE) break; /* not a relational op */
            p++; FoldScalar r = evalShift(); skipWs();
            if (!l.ok || !r.ok) return {};
            bool less = false, eq = false;
            bool numericCmp = false;
            switch (k) {
                case TK::EQ:  case TK::NE:
                    numericCmp = true; eq = (l.num == r.num); break;
                case TK::SPACESHIP:
                    return num(l.num < r.num ? -1.0 : (l.num == r.num ? 0.0 : 1.0));
                case TK::LT: case TK::GT: case TK::LE: case TK::GE:
                    numericCmp = l.numeric && r.numeric;
                    if (numericCmp) { less = l.num < r.num; eq = (l.num == r.num); }
                    else { std::string a = l.numeric ? std::to_string(l.num) : l.str;
                           std::string b = r.numeric ? std::to_string(r.num) : r.str;
                           less = a < b; eq = (a == b); }
                    break;
                case TK::STR_EQ: case TK::STR_NE:
                    { std::string a = l.numeric ? std::to_string(l.num) : l.str;
                      std::string b = r.numeric ? std::to_string(r.num) : r.str;
                      less = a < b; eq = (a == b); break; }
                case TK::STR_LT: case TK::STR_GT: case TK::STR_LE: case TK::STR_GE:
                    { std::string a = l.numeric ? std::to_string(l.num) : l.str;
                      std::string b = r.numeric ? std::to_string(r.num) : r.str;
                      less = a < b; eq = (a == b); break; }
                default: return {};
            }
            if (k == TK::LT || k == TK::LE || k == TK::STR_LT || k == TK::STR_LE)
                return num(less ? 1.0 : 0.0);
            if (k == TK::GT || k == TK::GE || k == TK::STR_GT || k == TK::STR_GE)
                return num((!less && !eq) ? 1.0 : 0.0);
            bool t = numericCmp ? (l.num == r.num) : eq;
            if (k == TK::NE || k == TK::STR_NE) t = !t;
            return num(t ? 1.0 : 0.0);
        }
        return l;
    }
    /* << >> */ FoldScalar evalShift() {
        FoldScalar l = evalAdditive(); skipWs();
        while (p < end) {
            TK k = (*T)[p].kind;
            if (k != TK::LSHIFT && k != TK::RSHIFT) break;
            p++; FoldScalar r = evalAdditive(); skipWs();
            if (!l.ok || !r.ok || !l.numeric || !r.numeric) return {};
            long long a = (long long)l.num, b = (long long)r.num;
            l.num = k == TK::LSHIFT ? (double)(a << b) : (double)(a >> b);
            l.numeric = true; l.str.clear();
        }
        return l;
    }
    /* + - . */ FoldScalar evalAdditive() {
        FoldScalar l = evalMultiplicative(); skipWs();
        while (p < end) {
            TK k = (*T)[p].kind;
            if (k != TK::PLUS && k != TK::MINUS && k != TK::DOT) break;
            p++; FoldScalar r = evalMultiplicative(); skipWs();
            if (!l.ok || !r.ok) return {};
            if (k == TK::DOT) {
                std::string a = l.numeric ? std::to_string(l.num) : l.str;
                std::string b = r.numeric ? std::to_string(r.num) : r.str;
                return sstr(a + b);
            }
            l.numeric = true; l.str.clear();
            if (k == TK::PLUS) l.num = l.num + r.num;
            else l.num = l.num - r.num;
        }
        return l;
    }
    /* * / % */ FoldScalar evalMultiplicative() {
        FoldScalar l = evalPower(); skipWs();
        while (p < end) {
            TK k = (*T)[p].kind;
            if (k != TK::STAR && k != TK::SLASH && k != TK::PERCENT) break;
            p++; FoldScalar r = evalPower(); skipWs();
            if (!l.ok || !r.ok) return {};
            if (k == TK::STAR) l.num = l.num * r.num;
            else if (k == TK::SLASH) l.num = r.num != 0.0 ? l.num / r.num : 0.0;
            else l.num = std::fmod(l.num, r.num);
            l.numeric = true; l.str.clear();
        }
        return l;
    }
    /* ** */ FoldScalar evalPower() {
        FoldScalar l = evalUnary(); skipWs();
        while (p < end && (*T)[p].kind == TK::STAR_STAR) {
            p++; FoldScalar r = evalUnary(); skipWs();
            if (!l.ok || !r.ok) return {};
            return num(std::pow(l.num, r.num));
        }
        return l;
    }
    /* ! unary- ~ */ FoldScalar evalUnary() {
        skipWs();
        if (p < end) {
            TK k = (*T)[p].kind;
            if (k == TK::NOT || k == TK::MINUS || k == TK::TILDE) {
                p++; FoldScalar r = evalUnary(); skipWs();
                if (!r.ok) return {};
                if (k == TK::MINUS) return num(-r.num);
                if (k == TK::TILDE) { long long a = (long long)r.num; return num((long long)~a); }
                return num(!r.isTruthy() ? 1.0 : 0.0);
            }
        }
        return evalPrimary();
    }
    /* primary: literal / $^O / $] / ( ) / do { } / defined &Sub */
    FoldScalar evalPrimary() {
        skipWs();
        if (p >= end) return {};
        const Token &t = (*T)[p];
        TK k = t.kind;
        if (k == TK::LPAREN) {
            p++; FoldScalar v = evalOr(); skipWs();
            if (p < end && (*T)[p].kind == TK::RPAREN) p++;
            return v;
        }
        if (k == TK::KW_DO) { p++; return evalDoBlock(); }
        if (k == TK::KW_DEFINED) {
            p++; /* defined */
            if (p < end && (*T)[p].kind == TK::AND) { /* & */
                p++;
                if (p < end && (*T)[p].kind == TK::IDENT) {
                    std::string name = (*T)[p].text; p++;
                    bool exists = isDefined && isDefined(name);
                    return num(exists ? 1.0 : 0.0);
                }
            }
            return {}; /* cannot determine definition */
        }
        if (k == TK::INT || k == TK::FLOAT) { p++; return num(toDouble(t.text)); }
        if (k == TK::STRING) {
            p++;
            std::string s = t.text;
            if (!s.empty() && s[0] == '\x01') s = s.substr(1);
            /* "$]" interpolation → perl version; the lexer leaves it as the
               literal `$]` (sometimes doubled) inside the string. */
            if (s.find("$]") != std::string::npos || s.find("]") == 0)
                return num(5.044); /* == perl_get_perl_version() "5.044000" */
            return sstr(s);
        }
        if (k == TK::SCALAR) {
            p++;
            if (t.text == "^O") return sstr("linux"); /* $^O on this platform */
            if (t.text == "]") return num(5.044);      /* bare $] */
            return {}; /* other scalar: cannot fold */
        }
        if (k == TK::IDENT && isDefined) return {}; /* bareword constant: not foldable */
        return {};
    }
    /* do { ... } : skip leading statement pragmas, return last expr value */
    FoldScalar evalDoBlock() {
        FoldScalar last;
        while (p < end && (*T)[p].kind != TK::RBRACE) {
            TK k = (*T)[p].kind;
            if (k == TK::SEMI) { p++; continue; }
            if (k == TK::IDENT && p + 1 < end && (*T)[p + 1].kind == TK::IDENT) {
                std::string a = (*T)[p].text, b = (*T)[p + 1].text;
                if (a == "no" || a == "use" || a == "strict" || a == "warnings" ||
                    a == "feature" || a == "integer") {
                    p += 2;
                    if (p < end && (*T)[p].kind == TK::SEMI) p++;
                    continue;
                }
            }
            FoldScalar v = evalOr();
            if (v.ok) last = v;
            else return last; /* stop folding if the tail can't be folded */
        }
        if (p < end && (*T)[p].kind == TK::RBRACE) p++;
        return last;
    }
};

/* Inline `use Module` by prepending module tokens.
   Also builds importMap (short → qualified) from @EXPORT and explicit import lists.
   Pragmas (strict/warnings/feature/parent/base/Exporter/Carp/POSIX/Scalar::Util etc)
   are handled or skipped.  Returns combined token list. */
static std::vector<Token> inlineModules(
         std::vector<Token> tokens,
         const std::string &baseDir,
         std::set<std::string> &loaded,
         std::map<std::string, std::map<std::string,std::string>> &importMap,
         std::map<std::string,NodePtr> *constMap = nullptr,
         Parser *parser = nullptr,
         bool isMainScript = true,
         const std::vector<std::string> &explicitImportNames = {})
{
    /* pragmas / perlc-internal built-in modules — not files to load, and
       (D113) must never trigger the "module not found" error below even
       though none of them have a corresponding .pm file on disk. This is
       every qualified module name codegen/parser special-case dispatch on
       internally, plus the handful of one-word pragmas perlc currently
       accepts silently (accepted-but-not-fully-modeled, e.g. `integer` —
       deliberately not hard-errored; see D113's write-up in TESTS.md for
       why this stays a conservative allowlist rather than a from-scratch
       Perl-semantics pragma engine). */
    static const std::set<std::string> PRAGMAS = {
        "strict","warnings","feature","parent","base","integer","utf8",
        "vars","locale","Config",
        "Exporter","Carp","POSIX","Scalar::Util",
        "List::Util","Data::Dumper","overload",
        "Math::BigInt","Math::BigInt::GMP","Math::BigFloat",
        "Math::BigRat","bignum","bigint","Math::BigInt::Calc",
        "File::Basename","Getopt::Long","DBI","DBD::SQLite",
        "threads","threads::shared","UNIVERSAL","Time::HiRes",
        "DynaLoader","XSLoader",
        "Cwd","Sys::Hostname","Time::Local","File::Which",
        "File::Spec","File::Spec::Unix","File::Spec::Functions",
        "File::Copy","File::Path","File::Find","File::Temp","Text::Wrap",
        "Storable","JSON::PP","JSON","Cpanel::JSON::XS","Time::Piece","Time::Seconds",
        "Text::CSV","Text::CSV_PP","Text::CSV_XS","Hash::Util",
        "Try::Tiny","List::MoreUtils","Term::ANSIColor","Encode",
        "Pod::Usage",
        "Archive::Tar",
        "App::Prove","App::Cpan","CPAN::Version",
        "ExtUtils::Packlist","ExtUtils::Installed",
        "Encode::Alias",
        "FindBin","Symbol","IPC::Open2","IPC::Open3",
        "IO::Handle","IO::File","IO::Socket","IO::Socket::INET","IO::Socket::IP",
        "Socket","MIME::Base64","Digest::MD5","Digest::SHA",
        "Getopt::Std","Text::ParseWords","File::Compare","File::stat",
        "English","if","experimental","PerlIO","PerlIO::scalar",
        "HTTP::Tiny","version","autodie",
        "Term::ReadLine","CGI","MIME::QuotedPrint","Digest","Text::Tabs",
        "FileHandle","IO::Seekable","IO::Pipe","IO::Select","IO::Socket::UNIX",
        "SelectSaver","Fatal","open","Test::More",
    };

    std::vector<Token> modTokens;   /* tokens from all inlined modules */
    std::vector<Token> constToks;   /* synthetic constant sub definitions */

    std::vector<std::string> searchDirsBase = {
        baseDir, baseDir + "/lib", "lib", "lib/lib/perl5", "."
    };
    searchDirsBase.insert(searchDirsBase.begin(),
                           g_extraLibDirs.begin(), g_extraLibDirs.end());
    appendHostIncDirs(searchDirsBase);

    /* D26: `use constant` declared inside an inlined module must not leak
       as a bareword-global sub the way it does for the main script's own
       constants — real Perl only exposes it unqualified when actually
       exported. ownExports/visibleUnqualified capture this module's own
       @EXPORT (default-export set); explicitImportNames (passed down from
       the `use Module qw(...)` call site that pulled this file in)
       overrides the default when non-empty, matching Exporter semantics
       (an explicit import list replaces @EXPORT, it doesn't add to it).
       currentPackage tracks `package NAME;` as we scan, so the always-
       created qualified sub (Package::NAME) names the right package. */
    auto ownExports = scanExports(tokens);
    std::set<std::string> visibleUnqualified;
    if (!explicitImportNames.empty())
        visibleUnqualified.insert(explicitImportNames.begin(), explicitImportNames.end());
    else if (ownExports.count("EXPORT"))
        visibleUnqualified.insert(ownExports["EXPORT"].begin(), ownExports["EXPORT"].end());
    std::string currentPackage = "main";

    /* D246: a module's `BEGIN` before `use Other` must run before Other.
       Real perl runs that BEGIN at compile time, then loads Other.
       Hoisting every dependency to the front of the module runs Other
       first, so `*FLAG = \&Parent::FLAG` copies nothing and a later
       bareword stays the true string "FLAG". File-scope uses inside a
       module are spliced at the use site, then the caller's package is
       restored. The main script still hoists (a runtime statement
       before `use` runs after the module). A require nested in a sub
       stays hoisted so the module body is not pasted into the sub. */
    size_t i = 0;
    auto depthAt = [&](size_t pos) -> int {
        int d = 0;
        size_t n = pos < tokens.size() ? pos : tokens.size();
        for (size_t k = 0; k < n; k++) {
            TK tk = tokens[k].kind;
            if (tk == TK::LBRACE || tk == TK::LPAREN || tk == TK::LBRACKET)
                d++;
            else if (tk == TK::RBRACE || tk == TK::RPAREN || tk == TK::RBRACKET) {
                if (d > 0) d--;
            }
        }
        return d;
    };
    auto placeExpanded = [&](std::vector<Token> expanded) {
        if (!expanded.empty() && expanded.back().kind == TK::EOF_TOK)
            expanded.pop_back();
        if (!isMainScript && depthAt(i) == 0) {
            expanded.push_back({TK::KW_PACKAGE, "package", 0});
            expanded.push_back({TK::IDENT,
                currentPackage.empty() ? std::string("main") : currentPackage, 0});
            expanded.push_back({TK::SEMI, ";", 0});
            size_t n = expanded.size();
            tokens.insert(tokens.begin() + static_cast<std::ptrdiff_t>(i),
                          expanded.begin(), expanded.end());
            i += n;
        } else {
            modTokens.insert(modTokens.end(), expanded.begin(), expanded.end());
        }
    };

    for (; i < tokens.size(); ) {
        if (tokens[i].kind == TK::KW_PACKAGE && i + 1 < tokens.size() &&
            tokens[i+1].kind == TK::IDENT) {
            currentPackage = tokens[i+1].text;
        }
        /* ── require "file.pm" or require Module::Name ── */
        if (tokens[i].kind == TK::KW_REQUIRE &&
            i + 1 < tokens.size() &&
            (tokens[i+1].kind == TK::IDENT || tokens[i+1].kind == TK::STRING)) {
            std::string rawName = tokens[i+1].text;
            /* double-quoted STRING tokens have a leading \x01 marker — strip it */
            if (!rawName.empty() && rawName[0] == '\x01') rawName = rawName.substr(1);
            /* advance past: require <name> ; */
            size_t j = i + 2;
            while (j < tokens.size() && tokens[j].kind != TK::SEMI) j++;
            i = (j < tokens.size()) ? j + 1 : j;

            /* convert to module name (for loaded tracking) and file path */
            std::string modName = rawName, modPath = rawName;
            if (rawName.find('/') != std::string::npos ||
                (rawName.size() > 3 && rawName.substr(rawName.size()-3) == ".pm")) {
                /* file path form: "Foo/Bar.pm" */
                modPath = rawName;
                /* strip .pm and convert / to :: for the loaded key */
                if (modPath.size() > 3 && modPath.substr(modPath.size()-3) == ".pm")
                    modName = modPath.substr(0, modPath.size()-3);
                /* "Foo/Bar.pm" and Foo::Bar are one loaded key. */
                {
                    std::string key;
                    for (char c : modName) {
                        if (c == '/') key += "::";
                        else key += c;
                    }
                    modName = std::move(key);
                }
            } else {
                /* module name form: Foo::Bar */
                modPath = rawName;
                for (char &c : modPath) if (c == ':') c = '/';
                while (modPath.find("//") != std::string::npos)
                    modPath.replace(modPath.find("//"), 2, "/");
                modPath += ".pm";
            }
            if (PRAGMAS.count(modName) || loaded.count(modName)) continue;
            /* helper: load and inline one file into modTokens */
            auto tryInlineFile = [&](const std::string &fullPath) -> bool {
                if (access(fullPath.c_str(), R_OK) != 0) return false;
                loaded.insert(modName);
                std::string src = readFile(fullPath);
                /* D128: the module's resolved fullPath is registered and
                   stamped onto its tokens so a parse error inside an
                   inlined module reports the module file's own name and
                   line, not the main script's. Token::file is a stable
                   registry pointer, so the by-value splice below keeps
                   the tag intact. */
                Lexer modLexer(src, fullPath);
                auto modToks = modLexer.tokenize();
                if (!modToks.empty() && modToks.back().kind == TK::EOF_TOK) modToks.pop_back();
                auto expanded = inlineModules(modToks, dirOf(fullPath), loaded, importMap, constMap, parser,
                                               /*isMainScript=*/false, /*explicitImportNames=*/{});
                if (!expanded.empty() && expanded.back().kind == TK::EOF_TOK) expanded.pop_back();
                /* D112 is fixed in codegen.cpp instead (package-qualified
                   global storage keys) — a bare-block wrap here was tried
                   first but breaks named subs' visibility into their own
                   module's file-scope `my` variables, since named subs
                   resolve free variables by name through the global
                   registry, not through genuine lexical closure capture
                   over enclosing blocks. See TESTS.md D112. */
                placeExpanded(std::move(expanded));
                return true;
            };
            /* absolute path: use directly */
            if (!modPath.empty() && modPath[0] == '/') { tryInlineFile(modPath); continue; }
            for (auto &dir : searchDirsBase) {
                if (tryInlineFile(dir + "/" + modPath)) break;
            }
            continue;
        }

        if (tokens[i].kind != TK::KW_USE ||
            i + 1 >= tokens.size() ||
            (tokens[i+1].kind != TK::IDENT && tokens[i+1].kind != TK::KW_IF &&
             tokens[i+1].kind != TK::KW_UNLESS &&
             tokens[i+1].kind != TK::KW_OPEN)) {
            i++;
            continue;
        }

        std::string modName = tokens[i+1].text;

        /* find semicolon end of this use statement. D170: also stop at
           EOF_TOK — the lexer always appends one trailing EOF_TOK
           sentinel (the last element of `tokens`), but this loop only
           ever checked "not SEMI", so a malformed/truncated `use`
           statement with no semicolon before end-of-input ran straight
           past that sentinel to `j == tokens.size()` — one past the
           last valid index. `useEnd` (and the many `tokens[useEnd]`/
           `tokens[useEnd-1]`/backward-scan-from-useEnd accesses all
           through this function) then indexed out of bounds, an
           assertion-failure crash in debug libstdc++, undefined
           behavior otherwise. Found via a non-Perl `/usr/bin/perldoc`
           (a plain shell-script placeholder on this system, not
           actually Perl) being fed to perlc by mistake during a
           real-script survey — but the underlying bounds bug is real
           and applies to any genuinely malformed/truncated .pl input,
           which perlc should reject gracefully, never crash on. */
        /* D219: a semicolon inside braces/parens/brackets belongs to
           the use statement (`use if do { no integer; COND }, 'Mod'`).
           The first-semi scan split that statement and left the comma
           and module name for the parser. Depth 0 still stops at `;`,
           and at EOF_TOK (D170). */
        size_t j = i + 2;
        int useDepth = 0;
        while (j < tokens.size() && tokens[j].kind != TK::EOF_TOK) {
            TK k = tokens[j].kind;
            if (k == TK::LBRACE || k == TK::LPAREN || k == TK::LBRACKET) useDepth++;
            else if (k == TK::RBRACE || k == TK::RPAREN || k == TK::RBRACKET) {
                if (useDepth > 0) useDepth--;
            } else if (k == TK::SEMI && useDepth == 0) break;
            j++;
        }
        size_t useEnd = j;  /* index of SEMI (or EOF_TOK if unterminated) */
        i = (j < tokens.size() && tokens[j].kind == TK::SEMI) ? j + 1 : j;

        /* use if / use unless COND, MODULE, ARGS — compile-time
            conditional use. `if` loads MODULE when COND is true;
            `unless` when COND is false (real Perl defers to the if /
            unless pragma's import/unimport, which runs at compile
            time). perlc constant-folds the condition here so the whole
            `use` becomes a no-op when it doesn't apply. The module
            name is usually a quoted string (a ::-bareword is illegal
            under `strict subs`), so strip the surrounding quotes and
            any interpolating `\x01` prefix before resolving it. */
        bool isUnless = (modName == "unless");
        if (modName == "if" || isUnless) {
            /* find the 'use' keyword (token stream already had `i` advanced
               past the statement at line ~1007) and the top-level COMMA that
               separates the condition from the module name. The comma may be
               nested inside the condition (e.g. `use if @a, "M"` would be
               rare, but a do-block like `use if do { ... }, "M"` must not
               stop at the ';' inside the block — that one is at depth>0 and
               already excluded; here we only skip COMMAs inside () {} []). */
            size_t ui = useEnd;
            while (ui > 0 && tokens[ui].kind != TK::KW_USE) ui--;
            size_t condStart = ui + 2;  /* first token after if/unless */
            size_t commaPos = std::string::npos;
            int depth = 0;
            for (size_t c = condStart; c < useEnd; c++) {
                TK k = tokens[c].kind;
                if (k == TK::LPAREN || k == TK::LBRACE || k == TK::LBRACKET) depth++;
                else if (k == TK::RPAREN || k == TK::RBRACE || k == TK::RBRACKET) {
                    if (depth > 0) depth--;
                } else if (k == TK::COMMA && depth == 0) {
                    commaPos = c; break;
                }
            }
            if (commaPos == std::string::npos) continue;
            /* Fold the condition; treat any un-foldable condition as a
               no-op (module not loaded), matching the pre-existing
               literal-only behaviour for conditions perlc can't evaluate. */
            CondFolder folder;
            folder.T = &tokens;
            folder.p = condStart;
            folder.end = commaPos;
            folder.isDefined = [&](const std::string &n) { return constMap->count(n) != 0; };
            FoldScalar v = folder.eval();
            if (!v.ok) continue;
            bool apply = isUnless ? !v.isTruthy() : v.isTruthy();
            if (!apply) continue;
            /* module name: first token after the (top-level) comma, with the
               leading \x01 marker and surrounding quotes stripped. */
            size_t mStart = commaPos + 1;
            while (mStart < useEnd && tokens[mStart].kind == TK::COMMA) mStart++;
            if (mStart >= useEnd) continue;
            std::string m = tokens[mStart].text;
            if (!m.empty() && m[0] == '\x01') m = m.substr(1);
            if (m.size() >= 2 &&
                ((m.front() == '"' && m.back() == '"') ||
                 (m.front() == '\'' && m.back() == '\'')))
                m = m.substr(1, m.size() - 2);
            if (m.empty()) continue;
            modName = std::move(m);
        }

        /* ── use constant NAME => VALUE  or  use constant { NAME => V, ... } */
        if (modName == "constant") {
            size_t k = /* skip past 'use constant' */ (tokens[i-1-1].text == "constant" ? i-1-1 : 2);
            /* find position right after 'constant' ident */
            k = /* tokens[i-1] is SEMI, so look between IDENT('constant') and SEMI */
                0; /* re-scan */
            /* find 'use constant' index */
            size_t useIdx = i - (useEnd - (/* from original i */ 0)) - 1;
            /* simpler: re-scan forward from useEnd-1 backwards... just scan constToks area */
            /* Actually: we already have useEnd (SEMI) and we know use starts at ~i-something.
               The tokens between 'constant' (tokens[useIdx+1]) and SEMI are the definition. */
            /* Re-derive: walk backwards from useEnd to find 'use' token */
            size_t ui = useEnd;
            while (ui > 0 && tokens[ui].kind != TK::KW_USE) ui--;
            /* tokens[ui] = 'use', tokens[ui+1] = 'constant', tokens[ui+2..useEnd-1] = definition */
            size_t defStart = ui + 2;
            size_t defEnd   = useEnd; /* exclusive */
            if (ui + 1 < tokens.size() && tokens[ui + 1].text == "if") {
                size_t cp = ui + 2;
                auto tname = [](const Token &t) {
                    std::string s = t.text;
                    if (!s.empty() && s[0] == '\x01') s = s.substr(1);
                    return s;
                };
                while (cp < useEnd && tname(tokens[cp]) != "constant") cp++;
                defStart = cp + 1;
                if (defStart < useEnd && tokens[defStart].kind == TK::COMMA) defStart++;
            }

            auto emitOneConstSub = [&](const std::string &subName, const std::vector<Token> &valTokens) {
                /* inject: sub SUBNAME { return VALUE; } */
                constToks.push_back({TK::KW_SUB,    "sub",    0});
                constToks.push_back({TK::IDENT,     subName,  0});
                constToks.push_back({TK::LBRACE,    "{",      0});
                constToks.push_back({TK::KW_RETURN, "return", 0});
                for (const auto &vt : valTokens) constToks.push_back(vt);
                constToks.push_back({TK::SEMI,      ";",      0});
                constToks.push_back({TK::RBRACE,    "}",      0});
            };
            auto emitConstSub = [&](const std::string &cname, const std::vector<Token> &valTokens) {
                if (isMainScript) {
                    /* No cross-package boundary — always create the
                       bareword-global sub (unchanged pre-D26 behavior). */
                    emitOneConstSub(cname, valTokens);
                    if (constMap && !valTokens.empty() && parser) {
                        auto parsed = Parser::parseExprFromTokens(valTokens, constMap);
                        if (parsed) (*constMap)[cname] = std::move(parsed);
                    }
                    return;
                }
                /* D26: constant declared inside an inlined module. Always
                   create the fully-qualified sub so explicit qualification
                   (Package::NAME) works, matching real Perl. Only ALSO
                   create the unqualified bareword-global sub when the name
                   is actually exported — real Perl constants are not
                   auto-exported just by being declared. */
                emitOneConstSub(currentPackage + "::" + cname, valTokens);
                if (visibleUnqualified.count(cname)) {
                    emitOneConstSub(cname, valTokens);
                    /* also record in constMap so bare NAME (without parens) resolves */
                    if (constMap && !valTokens.empty() && parser) {
                        /* W19: pass constMap so the value can reference
                           earlier constants (use constant B => A + 1). */
                        auto parsed = Parser::parseExprFromTokens(valTokens, constMap);
                        if (parsed) (*constMap)[cname] = std::move(parsed);
                    }
                }
            };

            auto extractValueTokens = [&](size_t start, size_t end) -> std::vector<Token> {
                if (start >= end) return {};
                /* if value starts with '(', scan forward to find the statement-ending ';'
                   then use paren-matching to capture the full expression */
                if (tokens[start].kind == TK::LPAREN) {
                    /* find the ';' that ends this use statement */
                    size_t semiEnd = end;
                    for (size_t s = start; s < end; s++) {
                        if (tokens[s].kind == TK::SEMI) { semiEnd = s; break; }
                    }
                    int depth = 1;
                    size_t p = start + 1;
                    while (p < semiEnd && depth > 0) {
                        if (tokens[p].kind == TK::LPAREN) depth++;
                        else if (tokens[p].kind == TK::RPAREN) depth--;
                        p++;
                    }
                    /* p now points past the matching ')' */
                    std::vector<Token> result(tokens.begin() + start, tokens.begin() + p);
                    return result;
                }
                /* value: the full multi-token expression up to `end`
                   (exclusive of the statement-ending ';'). Values such as
                   `-1`, `!!$flag`, `5 - 3`, or `$ENV{X}` are several
                   tokens; capturing only the first one truncated the
                   constant (silently wrong, e.g. `5 - 3` became `5`) or
                   produced an unparseable injected `sub NAME { return !; }`
                   — Encode.pm's `use constant DEBUG => !!$ENV{...}` hit
                   exactly this. */
                return std::vector<Token>(tokens.begin() + start, tokens.begin() + end);
            };

            if (defStart < defEnd && tokens[defStart].kind == TK::LBRACE) {
                /* use constant { NAME => VAL, NAME2 => VAL2, ... } */
                size_t p = defStart + 1;
                while (p < defEnd && tokens[p].kind != TK::RBRACE) {
                    if (tokens[p].kind == TK::IDENT && p+1 < defEnd &&
                        (tokens[p+1].kind == TK::FATARROW || tokens[p+1].kind == TK::COMMA)) {
                        std::string cname = tokens[p].text;
                        p += 2;
                        if (p < defEnd) {
                            /* block form: this entry's value ends at the
                               next top-level COMMA or the closing RBRACE —
                               NOT at defEnd (that's the whole block). The
                               multi-token capture below must not swallow
                               the following NAME => VAL pairs. */
                            size_t vEnd = p;
                            int bdepth = 0;
                            while (vEnd < defEnd) {
                                TK k = tokens[vEnd].kind;
                                if (k == TK::LPAREN || k == TK::LBRACKET || k == TK::LBRACE) bdepth++;
                                else if (k == TK::RPAREN || k == TK::RBRACKET || k == TK::RBRACE) {
                                    if (bdepth == 0) break;
                                    bdepth--;
                                }
                                else if (k == TK::COMMA && bdepth == 0) break;
                                vEnd++;
                            }
                            auto vtoks = extractValueTokens(p, vEnd);
                            emitConstSub(cname, vtoks);
                            p += vtoks.size();
                            /* skip past ')' if we captured one */
                            if (vtoks.size() > 0 && vtoks.back().kind == TK::RPAREN) p++;
                        }
                    } else p++;
                    if (p < defEnd && tokens[p].kind == TK::COMMA) p++;
                }
            } else if (defStart < defEnd) {
                /* use constant NAME => VALUE  or  use constant NAME VALUE */
                std::string cname = tokens[defStart].text;
                size_t valIdx = defStart + 1;
                if (valIdx < defEnd && (tokens[valIdx].kind == TK::FATARROW ||
                                        tokens[valIdx].kind == TK::COMMA)) valIdx++;
                if (valIdx < defEnd) {
                    auto vtoks = extractValueTokens(valIdx, defEnd);
                    emitConstSub(cname, vtoks);
                }
            }
            continue;
        }

        /* ── Test::More (native) ── every assertion/diag name below is
           default-exported unconditionally (real Test::More ignores any
           import list for these — confirmed against the real installed
           module). `use Test::More tests => N;` additionally needs its
           plan count at BEGIN time (real Perl prints "1..N" immediately,
           before any other statement runs) — scan the raw tokens for a
           `tests => VALUE` pair and inject a synthetic
           `Test::More::__set_plan(VALUE);` call via constToks, which
           gets spliced in ahead of the whole program, matching that
           BEGIN-time ordering. */
        if (modName == "Test::More") {
            static const char *tmNames[] = {
                "ok","is","isnt","like","unlike","cmp_ok","pass","fail",
                "diag","note","done_testing","subtest", nullptr
            };
            for (int ti = 0; tmNames[ti]; ti++)
                importMap[""][tmNames[ti]] = std::string("Test::More::") + tmNames[ti];

            size_t mnIdx = useEnd;
            while (mnIdx > 0 && tokens[mnIdx].text != modName) mnIdx--;
            size_t afterMod = mnIdx + 1;
            for (size_t p = afterMod; p < useEnd; p++) {
                if (tokens[p].kind == TK::IDENT && tokens[p].text == "tests" &&
                    p + 1 < useEnd &&
                    (tokens[p+1].kind == TK::FATARROW || tokens[p+1].kind == TK::COMMA)) {
                    size_t vStart = p + 2;
                    if (vStart < useEnd) {
                        constToks.push_back({TK::IDENT,  "Test::More::__set_plan", 0});
                        constToks.push_back({TK::LPAREN, "(", 0});
                        for (size_t q = vStart; q < useEnd; q++) constToks.push_back(tokens[q]);
                        constToks.push_back({TK::RPAREN, ")", 0});
                        constToks.push_back({TK::SEMI,   ";", 0});
                    }
                    break;
                }
            }
            continue;
        }

        /* extract explicit import list: use Module qw(...) or use Module ('a','b') */
        /* tokens between modName and SEMI */
        std::vector<std::string> explicitImports;
        {
            size_t p = /* skip 'use' and modName, both already consumed */ 0;
            /* find the IDENT token for modName in the original stream — it's at useEnd-? */
            /* we need position of first token after modName in this use stmt */
            /* walk back from useEnd to find modName. The module-name
               token may be a STRING rather than an IDENT — e.g. a quoted
               module name in `use if 1, "My::Flag"` — whose text still
               carries the lexer's leading `\x01` interpolating marker and
               possibly surrounding quotes. Compare the de-prefixed,
               unquoted form so the walk-back lands on the real module
               token instead of collapsing to index 0 (which would make
               explicitImports garbage and skip default export). */
            size_t mnIdx = useEnd;
            while (mnIdx > 0) {
                std::string t = tokens[mnIdx].text;
                if (!t.empty() && t[0] == '\x01') t = t.substr(1);
                if (t.size() >= 2 &&
                    ((t.front() == '\'' && t.back() == '\'') ||
                     (t.front() == '"' && t.back() == '"')))
                    t = t.substr(1, t.size() - 2);
                if (t == modName) break;
                mnIdx--;
            }
            size_t afterMod = mnIdx + 1;
            if (afterMod < useEnd)
                explicitImports = extractQw(tokens, afterMod, useEnd);
        }

        /* D30: Time::HiRes — built-in (no .pm file), like POSIX/
           Scalar::Util/Carp. Unlike those, `time`/`sleep` are lexer
           keywords with pre-existing (integer-only) builtin behavior, so
           overriding them must be opt-in per real Perl semantics — a
           bare `use Time::HiRes;` with no import list does NOT override
           the builtin time()/sleep() (confirmed against real Perl).
           Populate importMap only for explicitly requested names,
           exactly mirroring the qw(...) list, with no default-export
           fallback; the parser separately checks importMap_ at its
           KW_TIME/KW_SLEEP sites, and codegen recognizes the qualified
           "Time::HiRes::*" call names for all of them (including
           gettimeofday/usleep, which aren't keywords and so work via the
           same always-available bareword dispatch POSIX::floor uses). */
        if (modName == "Time::HiRes") {
            for (auto &name : explicitImports)
                importMap[""][name] = "Time::HiRes::" + name;
            continue;
        }

        /* Time::Piece — unlike Time::HiRes above, real Time::Piece's
           @EXPORT unconditionally overrides localtime/gmtime the moment
           `use Time::Piece;` appears (confirmed against real Perl: no
           import list needed) — so, unlike Time::HiRes, these two map
           regardless of explicitImports. The parser's KW_LOCALTIME/
           KW_GMTIME site checks importMap_ for exactly this pair to
           decide whether scalar-context localtime/gmtime should return a
           blessed Time::Piece object instead of the ctime()-style string;
           list context is unaffected either way. Time::Seconds' 8
           ONE_* constants are @EXPORT too (real module has no
           @EXPORT_OK gate on them). */
        if (modName == "Time::Piece") {
            importMap[""]["localtime"] = "Time::Piece::localtime";
            importMap[""]["gmtime"] = "Time::Piece::gmtime";
            for (auto &name : explicitImports) {
                if (name == "localtime" || name == "gmtime") continue;
                importMap[""][name] = "Time::Piece::" + name;
            }
            continue;
        }
        if (modName == "Time::Seconds") {
            /* real @Time::Seconds::EXPORT (probed from the host perl,
               v1.41) — all 9 are default-exported, no import list needed. */
            static const char *oneConsts[] = {
                "ONE_MINUTE","ONE_HOUR","ONE_DAY","ONE_WEEK","ONE_MONTH",
                "ONE_YEAR","ONE_FINANCIAL_MONTH","LEAP_YEAR","NON_LEAP_YEAR",
            };
            for (const char *c : oneConsts) importMap[""][c] = std::string("Time::Seconds::") + c;
            continue;
        }

        /* Tier 1 native modules (Cwd / Sys::Hostname / Time::Local /
           File::Spec::Functions). No .pm file exists for these — the
           functionality is dispatched natively by name in codegen. Just
           map the requested short names to their qualified call names so
           parseCall/parseBareCall resolve them (same model as Time::HiRes
           above). A bare `use Cwd;` needs no importMap entries: Cwd's
           @EXPORT names (cwd/getcwd) are already in codegen's bare-name
           dispatch. */
        if (modName == "Fcntl" || modName == "POSIX" || modName == "Errno" ||
            modName == "File::Glob") {
            /* Native constant modules (Fcntl/POSIX/Errno): the requested
               names map to qualified constant calls (codegen resolves
               them through the generated value table). Tag specs (:seek,
               :flock, :DEFAULT, ...) expand to the module's real default
               export set — probed from real perl's @EXPORT/@EXPORT_OK and
               the survey-3 constant list; unknown bare names still die
               "not exported" like real Exporter (validated below). */
            static const std::map<std::string, std::vector<std::string>>
                nativeTagExports = {
                {"Fcntl", {
                    /* :DEFAULT = the real @Fcntl::EXPORT set (probed from
                       the host perl; note SEEK_* / LOCK_* are @EXPORT_OK,
                       NOT @EXPORT — matching real Fcntl) */
                    "FD_CLOEXEC","F_ALLOCSP","F_ALLOCSP64","F_COMPAT",
                    "F_DUP2FD","F_DUPFD","F_EXLCK","F_FREESP","F_FREESP64",
                    "F_FSYNC","F_FSYNC64","F_GETFD","F_GETFL","F_GETLK",
                    "F_GETLK64","F_GETOWN","F_NODNY","F_POSIX","F_RDACC",
                    "F_RDDNY","F_RDLCK","F_RWACC","F_RWDNY","F_SETFD",
                    "F_SETFL","F_SETLK","F_SETLK64","F_SETLKW","F_SETLKW64",
                    "F_SETOWN","F_SHARE","F_SHLCK","F_UNLCK","F_UNSHARE",
                    "F_WRACC","F_WRDNY","F_WRLCK",
                    "O_ACCMODE","O_ALIAS","O_APPEND","O_ASYNC","O_BINARY",
                    "O_CREAT","O_DEFER","O_DIRECT","O_DIRECTORY","O_DSYNC",
                    "O_EXCL","O_EXLOCK","O_LARGEFILE","O_NDELAY","O_NOCTTY",
                    "O_NOFOLLOW","O_NOINHERIT","O_NONBLOCK","O_RANDOM",
                    "O_RAW","O_RDONLY","O_RDWR","O_RSRC","O_RSYNC",
                    "O_SEQUENTIAL","O_SHLOCK","O_SYNC","O_TEMPORARY",
                    "O_TEXT","O_TRUNC","O_WRONLY",
                }},
                {"POSIX", {
                    /* real POSIX's %EXPORT tags carry the LC_* constants
                       (probed) */
                    "LC_ALL","LC_COLLATE","LC_CTYPE","LC_NUMERIC",
                    "LC_MONETARY","LC_MESSAGES",
                    "EXIT_SUCCESS","EXIT_FAILURE",
                }},
                {"Errno", {}},
                {"File::Glob", {
                    /* real File::Glob's @EXPORT is empty — a bare `use
                       File::Glob;` exports nothing; :bsd_glob/:glob (below)
                       are the only tags real scripts actually use. */
                }},
            };
            /* Tags per real module: Fcntl %EXPORT_TAGS
               (:seek => SEEK_*, :flock => LOCK_*, :DEFAULT => @EXPORT,
                :ALL => everything); POSIX similar. */
            static const std::map<std::string,
                std::map<std::string, std::vector<std::string>>> nativeTags = {
                {"Fcntl", {
                    {"seek", {"SEEK_SET","SEEK_CUR","SEEK_END"}},
                    {"flock", {"LOCK_SH","LOCK_EX","LOCK_UN","LOCK_NB"}},
                    {"mode", {"S_ISUID","S_ISGID","S_ISVTX","S_ISTXT",
                         "S_IFREG","S_IFDIR","S_IFLNK","S_IFSOCK","S_IFBLK",
                         "S_IFCHR","S_IFIFO","S_IFWHT","S_ENFMT","S_IRUSR",
                         "S_IWUSR","S_IXUSR","S_IRWXU","S_IRGRP","S_IWGRP",
                         "S_IXGRP","S_IRWXG","S_IROTH","S_IWOTH","S_IXOTH",
                         "S_IRWXO","S_IREAD","S_IWRITE","S_IEXEC","S_ISREG",
                         "S_ISDIR","S_ISLNK","S_ISSOCK","S_ISBLK","S_ISCHR",
                         "S_ISFIFO","S_IFMT","S_IMODE"}},
                    {"DEFAULT", {}},   /* overridden above by the DEFAULT branch */
                }},
                {"POSIX", {
                    {"all", {"LC_ALL","LC_COLLATE","LC_CTYPE","LC_NUMERIC",
                             "LC_MONETARY","LC_MESSAGES"}},
                    /* D162: :errno_h/:locale_h/:sys_wait_h — probed from
                       the real installed POSIX's own %EXPORT_TAGS; found
                       missing via two real scripts (dpkg-genchanges:
                       `use POSIX qw(:errno_h :locale_h);`, dpkg-
                       buildpackage: `use POSIX qw(:sys_wait_h);`), which
                       died "is not defined in %EXPORT_TAGS of the POSIX
                       module" before this. LC_SYNTAX/LC_TOD (real
                       locale_h) and EOTHER/EPROCLIM (real errno_h) are
                       deliberately omitted — they aren't defined on this
                       platform in real Perl either (verified: `POSIX->
                       LC_SYNTAX()` dies "not a valid POSIX macro" on the
                       real, installed module too), so the existing
                       unknown-macro die in perl_native_constant already
                       matches real behavior for them without needing an
                       entry here. `errno_h`'s "errno" and `locale_h`'s
                       "setlocale"/"localeconv" are real functions, not
                       constants — dispatched separately in codegen.cpp/
                       runtime.c, not through perl_native_constant. */
                    {"errno_h", {"E2BIG","EACCES","EADDRINUSE",
                        "EADDRNOTAVAIL","EAFNOSUPPORT","EAGAIN","EALREADY",
                        "EBADF","EBADMSG","EBUSY","ECANCELED","ECHILD",
                        "ECONNABORTED","ECONNREFUSED","ECONNRESET",
                        "EDEADLK","EDESTADDRREQ","EDOM","EDQUOT","EEXIST",
                        "EFAULT","EFBIG","EHOSTDOWN","EHOSTUNREACH","EIDRM",
                        "EILSEQ","EINPROGRESS","EINTR","EINVAL","EIO",
                        "EISCONN","EISDIR","ELOOP","EMFILE","EMLINK",
                        "EMSGSIZE","ENAMETOOLONG","ENETDOWN","ENETRESET",
                        "ENETUNREACH","ENFILE","ENOBUFS","ENODATA","ENODEV",
                        "ENOENT","ENOEXEC","ENOLCK","ENOLINK","ENOMEM",
                        "ENOMSG","ENOPROTOOPT","ENOSPC","ENOSR","ENOSTR",
                        "ENOSYS","ENOTBLK","ENOTCONN","ENOTDIR","ENOTEMPTY",
                        "ENOTRECOVERABLE","ENOTSOCK","ENOTSUP","ENOTTY",
                        "ENXIO","EOPNOTSUPP","EOVERFLOW","EOWNERDEAD",
                        "EPERM","EPFNOSUPPORT","EPIPE","EPROTO",
                        "EPROTONOSUPPORT","EPROTOTYPE","ERANGE","EREMOTE",
                        "ERESTART","EROFS","ESHUTDOWN","ESOCKTNOSUPPORT",
                        "ESPIPE","ESRCH","ESTALE","ETIME","ETIMEDOUT",
                        "ETOOMANYREFS","ETXTBSY","EUSERS","EWOULDBLOCK",
                        "EXDEV","errno"}},
                    {"locale_h", {"LC_ALL","LC_COLLATE","LC_CTYPE",
                        "LC_MESSAGES","LC_MONETARY","LC_NUMERIC","LC_TIME",
                        "LC_IDENTIFICATION","LC_MEASUREMENT","LC_PAPER",
                        "LC_TELEPHONE","LC_ADDRESS","LC_NAME","LC_SYNTAX",
                        "LC_TOD","NULL","localeconv","setlocale"}},
                    {"sys_wait_h", {"WEXITSTATUS","WIFEXITED","WIFSIGNALED",
                        "WIFSTOPPED","WNOHANG","WSTOPSIG","WTERMSIG",
                        "WUNTRACED"}},
                    /* D165: :fcntl_h — found missing via a real
                       dpkg-genbuildinfo script (`use POSIX qw(:fcntl_h
                       :locale_h strftime);`). Probed from the real
                       installed POSIX's own %EXPORT_TAGS. The S_IS*
                       names here (S_ISREG etc.) are real FUNCTIONS
                       (mode-testing predicates, e.g. S_ISDIR($mode)),
                       not constants — despite similar S_IS*-vs-S_IxUSR
                       naming, only S_ISUID/S_ISGID are plain constants;
                       dispatched separately in codegen.cpp/runtime.c,
                       not through perl_native_constant. `creat` is
                       likewise a real function, not a constant. */
                    {"fcntl_h", {"FD_CLOEXEC","F_DUPFD","F_GETFD","F_GETFL",
                        "F_GETLK","F_RDLCK","F_SETFD","F_SETFL","F_SETLK",
                        "F_SETLKW","F_UNLCK","F_WRLCK","O_ACCMODE",
                        "O_APPEND","O_CREAT","O_EXCL","O_NOCTTY",
                        "O_NONBLOCK","O_RDONLY","O_RDWR","O_TRUNC",
                        "O_WRONLY","SEEK_CUR","SEEK_END","SEEK_SET",
                        "S_IRGRP","S_IROTH","S_IRUSR","S_IRWXG","S_IRWXO",
                        "S_IRWXU","S_ISBLK","S_ISCHR","S_ISDIR","S_ISFIFO",
                        "S_ISGID","S_ISLNK","S_ISREG","S_ISSOCK","S_ISUID",
                        "S_IWGRP","S_IWOTH","S_IWUSR","creat"}},
                }},
                {"File::Glob", {
                    /* real %File::Glob::EXPORT_TAGS: :bsd_glob and :glob
                       are identical (both export bsd_glob + every GLOB_*
                       constant) — GLOB_ERROR ($File::Glob::ERROR, a
                       scalar, not a constant sub) and csh_glob are
                       deliberately not covered. */
                    {"bsd_glob", {"bsd_glob","GLOB_ABEND","GLOB_ALPHASORT",
                        "GLOB_ALTDIRFUNC","GLOB_BRACE","GLOB_CSH","GLOB_ERR",
                        "GLOB_LIMIT","GLOB_MARK","GLOB_NOCASE","GLOB_NOCHECK",
                        "GLOB_NOMAGIC","GLOB_NOSORT","GLOB_NOSPACE",
                        "GLOB_QUOTE","GLOB_TILDE"}},
                    {"glob", {"bsd_glob","GLOB_ABEND","GLOB_ALPHASORT",
                        "GLOB_ALTDIRFUNC","GLOB_BRACE","GLOB_CSH","GLOB_ERR",
                        "GLOB_LIMIT","GLOB_MARK","GLOB_NOCASE","GLOB_NOCHECK",
                        "GLOB_NOMAGIC","GLOB_NOSORT","GLOB_NOSPACE",
                        "GLOB_QUOTE","GLOB_TILDE"}},
                    /* real File::Glob's `:globally` isn't a normal
                       %EXPORT_TAGS entry at all — it's a special pragma
                       File::Glob's import() intercepts to make its
                       bsd_glob override the CORE::glob() builtin
                       process-wide. perlc's core glob() already matches
                       bsd_glob's own corrected (D157) behavior, so this
                       is a recognized no-op rather than a real export
                       list. */
                    {"globally", {}},
                }},
            };
            std::vector<std::string> names = explicitImports;
            bool hasTag = false;
            for (auto &name : names)
                if (!name.empty() && name[0] == ':') hasTag = true;
            if (hasTag) {
                std::vector<std::string> expanded;
                for (auto &name : names) {
                    if (!name.empty() && name[0] == ':') {
                        std::string tag = name.substr(1);
                        if (tag == "DEFAULT" || tag == "all" || tag == "ALL") {
                            for (auto &n2 : nativeTagExports.at(modName))
                                expanded.push_back(n2);
                        } else {
                            auto &tagmap = nativeTags.at(modName);
                            auto it = tagmap.find(tag);
                            if (it == tagmap.end()) {
                                throw std::runtime_error("\"" + name +
                                    "\" is not defined in %EXPORT_TAGS of the " +
                                    modName + " module");
                            }
                            for (auto &n2 : it->second)
                                expanded.push_back(n2);
                        }
                    } else {
                        expanded.push_back(name);
                    }
                }
                names = expanded;
            }
            for (auto &name : names) {
                if (!name.empty() && name[0] == '\x01') name = name.substr(1);
                if (name.empty() || name[0] == ':') continue;
                importMap[currentPackage][name] = modName + "::" + name;
            }
            if (getenv("PERLC_DEBUG_IMPORTS")) {
                fprintf(stderr, "FcntlImport: %s -> %zu names\n", modName.c_str(), names.size());
                for (auto &name : names) fprintf(stderr, "  [%s]\n", name.c_str());
            }
            continue;
        }
        if (modName == "Try::Tiny") {
            std::vector<std::string> names = explicitImports;
            if (names.empty()) names = {"try","catch","finally"};
            for (auto &name : names) {
                if (!name.empty() && name[0] == '\x01') name = name.substr(1);
                if (name.empty() || name[0] == ':') continue;
                importMap[""][name] = "Try::Tiny::" + name;
            }
            continue;
        }
        if (modName == "Pod::Usage") {
            std::vector<std::string> names = explicitImports;
            if (names.empty()) names = {"pod2usage"};
            for (auto &name : names) {
                if (!name.empty() && name[0] == '&') name = name.substr(1);
                if (!name.empty() && name[0] == '\x01') name = name.substr(1);
                if (name.empty() || name[0] == ':') continue;
                importMap[""][name] = "Pod::Usage::" + name;
            }
            continue;
        }
        /* D299f: List::Util's functions other than the builtin keywords
           (sum/min/max/first/any/all/none/uniq/reduce) are native too */
        if (modName == "List::Util") {
            static const std::set<std::string> kw = {"sum","min","max","first","any",
                                                     "all","none","uniq","reduce"};
            for (auto name : explicitImports) {
                if (!name.empty() && name[0] == '\x01') name = name.substr(1);
                if (name.empty() || name[0] == ':' || kw.count(name)) continue;
                importMap[currentPackage][name] = "List::Util::" + name;
            }
        }
        if (modName == "List::MoreUtils" || modName == "Term::ANSIColor" ||
            modName == "Encode" || modName == "Hash::Util") {
            std::vector<std::string> names = explicitImports;
            if (names.empty() && modName == "Term::ANSIColor")
                names = {"color","colored"};
            if (names.empty() && modName == "Encode")
                names = {"decode","decode_utf8","encode","encode_utf8",
                         "str2bytes","bytes2str","encodings","find_encoding",
                         "find_mime_encoding","clone_encoding"};
            if (modName == "Term::ANSIColor") {
                /* D154: :constants / :pushpop — the 43 attribute/color
                   constants (real %EXPORT_TAGS; :pushpop's PUSHCOLOR/
                   POPCOLOR/LOCALCOLOR and :constants256 are not implemented). */
                static const char *ansiTagConsts[] = { "CLEAR","RESET","BOLD","DARK","FAINT","ITALIC","UNDERLINE","UNDERSCORE","BLINK","REVERSE","CONCEALED","BLACK","RED","GREEN","YELLOW","BLUE","MAGENTA","CYAN","WHITE","ON_BLACK","ON_RED","ON_GREEN","ON_YELLOW","ON_BLUE","ON_MAGENTA","ON_CYAN","ON_WHITE","BRIGHT_BLACK","BRIGHT_RED","BRIGHT_GREEN","BRIGHT_YELLOW","BRIGHT_BLUE","BRIGHT_MAGENTA","BRIGHT_CYAN","BRIGHT_WHITE","ON_BRIGHT_BLACK","ON_BRIGHT_RED","ON_BRIGHT_GREEN","ON_BRIGHT_YELLOW","ON_BRIGHT_BLUE","ON_BRIGHT_MAGENTA","ON_BRIGHT_CYAN","ON_BRIGHT_WHITE", nullptr };
                std::vector<std::string> expanded;
                for (auto &nm : names) {
                    std::string t = (!nm.empty() && nm[0] == '\x01') ? nm.substr(1) : nm;
                    if (t == ":constants" || t == ":pushpop") {
                        for (int i = 0; ansiTagConsts[i]; i++) expanded.push_back(ansiTagConsts[i]);
                    } else {
                        expanded.push_back(nm);
                    }
                }
                names = expanded;
            }
            if (names.size() == 1 && (names[0] == ":all" || names[0] == ":DEFAULT")) {
                if (modName == "Encode")
                    names = {"decode","decode_utf8","encode","encode_utf8",
                             "encodings","find_encoding","from_to","is_utf8"};
            }
            for (auto &name : names) {
                if (!name.empty() && name[0] == '\x01') name = name.substr(1);
                if (name.empty() || name[0] == ':') continue;
                importMap[currentPackage][name] = modName + "::" + name;
            }
            continue;
        }
        if (modName == "Cwd" || modName == "Sys::Hostname" ||
            modName == "Time::Local" || modName == "File::Spec::Functions" ||
            modName == "File::Copy" || modName == "File::Path" ||
            modName == "File::Find" || modName == "File::Temp" ||
            modName == "Text::Wrap" || modName == "Storable" ||
            modName == "JSON::PP" || modName == "JSON" ||
            modName == "Cpanel::JSON::XS" || modName == "File::Which" ||
            modName == "URI::Escape") {
            /* File::Spec::Functions' real %EXPORT_TAGS defines
               ALL => [@EXPORT_OK, @EXPORT] — expand :ALL to that union.
               (Real File::Spec::Functions' %EXPORT_TAGS has only ALL.) */
            std::vector<std::string> names = explicitImports;
            if (modName == "File::Spec::Functions") {
                std::vector<std::string> expanded;
                for (auto &name : names) {
                    if (name.size() > 1 && name[0] == ':' &&
                        (name.substr(1) == "ALL" || name.substr(1) == "all")) {
                        /* @EXPORT_OK then @EXPORT, matching %EXPORT_TAGS ALL */
                        for (const char *ok : {"splitpath","splitdir","catpath",
                                               "abs2rel","rel2abs","devnull",
                                               "tmpdir","case_tolerant",
                                               "canonpath","catdir","catfile",
                                               "curdir","rootdir","updir",
                                               "no_upwards","file_name_is_absolute",
                                               "path","join"})
                            expanded.push_back(ok);
                    } else {
                        expanded.push_back(name);
                    }
                }
                names = expanded;
            }
            for (auto &name : names) {
                if (!name.empty() && name[0] == '\x01') name = name.substr(1);
                if (name.empty() || name[0] == ':') continue;
                importMap[currentPackage][name] = modName + "::" + name;
            }
            continue;
        }
        if (modName == "Getopt::Std" || modName == "Text::ParseWords" ||
            modName == "File::Compare" || modName == "File::stat" ||
            modName == "version" || modName == "HTTP::Tiny" ||
            modName == "English" || modName == "experimental" ||
            modName == "autodie" || modName == "PerlIO::scalar" ||
            modName == "Term::ReadLine" || modName == "CGI" ||
            modName == "MIME::QuotedPrint" || modName == "Digest" ||
            modName == "Text::Tabs" || modName == "FileHandle" ||
            modName == "IO::Seekable" || modName == "IO::Pipe" ||
            modName == "IO::Select" || modName == "IO::Socket::UNIX" ||
            modName == "SelectSaver" || modName == "Fatal" || modName == "open") {
            std::vector<std::string> names = explicitImports;
            for (auto &n0 : names)
                if (!n0.empty() && n0[0] == '\x01') n0 = n0.substr(1);
            if (names.size() == 1 && (names[0] == ":standard" || names[0] == ":html" ||
                                      names[0] == "standard" || names[0] == "html")) {
                if (modName == "CGI")
                    names = {"param","header","start_html","end_html","h1","h2","h3","p","br","hr",
                             "escapeHTML","escape","unescape","redirect","cookie","url","self_url",
                             "script_name","path_info","request_method","start_form","end_form",
                             "textfield","submit","hidden","password_field","textarea","div","span",
                             "b","i","ul","li","table","Tr","td","th","a","img"};
            }
            if (names.empty()) {
                if (modName == "Getopt::Std") names = {"getopt","getopts"};
                else if (modName == "Text::ParseWords")
                    names = {"shellwords","quotewords","parse_line"};
                else if (modName == "File::Compare") names = {"compare"};
                else if (modName == "File::stat") names = {"stat","lstat"};
                else if (modName == "version") names = {"qv"};
                else if (modName == "MIME::QuotedPrint") names = {"encode_qp","decode_qp"};
                else if (modName == "Text::Tabs") names = {"expand","unexpand"};
                else if (modName == "IO::Seekable") names = {"SEEK_SET","SEEK_CUR","SEEK_END"};
            }
            for (auto &name : names) {
                if (!name.empty() && name[0] == '\x01') name = name.substr(1);
                if (name.empty() || name[0] == ':') continue;
                importMap[currentPackage][name] = modName + "::" + name;
            }
            continue;
        }
        if (modName == "Symbol" || modName == "IPC::Open2" ||
            modName == "IPC::Open3" || modName == "MIME::Base64" ||
            modName == "Digest::MD5" || modName == "Digest::SHA" ||
            modName == "Socket" || modName == "FindBin") {
            std::vector<std::string> names = explicitImports;
            if (names.empty()) {
                if (modName == "Symbol")
                    names = {"gensym","qualify"};
                else if (modName == "IPC::Open2")
                    names = {"open2"};
                else if (modName == "IPC::Open3")
                    names = {"open3"};
                else if (modName == "MIME::Base64")
                    names = {"encode_base64","decode_base64"};
                else if (modName == "Socket")
                    names = {
                        "AF_INET","AF_INET6","AF_UNIX","AF_UNSPEC",
                        "PF_INET","PF_INET6","PF_UNIX",
                        "SOCK_STREAM","SOCK_DGRAM","SOCK_RAW","SOCK_SEQPACKET",
                        "SOL_SOCKET","SO_REUSEADDR","SO_KEEPALIVE","SO_LINGER",
                        "SO_BROADCAST","SO_OOBINLINE","SO_SNDBUF","SO_RCVBUF",
                        "SO_ERROR","SO_TYPE","SO_REUSEPORT",
                        "SHUT_RD","SHUT_WR","SHUT_RDWR","SOMAXCONN",
                        "MSG_NOSIGNAL","MSG_OOB","MSG_PEEK","MSG_DONTROUTE",
                        "INADDR_ANY","INADDR_BROADCAST","INADDR_LOOPBACK","INADDR_NONE",
                        "sockaddr_family","pack_sockaddr_in","unpack_sockaddr_in",
                        "sockaddr_in","pack_sockaddr_un","unpack_sockaddr_un",
                        "sockaddr_un","inet_aton","inet_ntoa",
                    };
                /* Digest::* and FindBin have empty @EXPORT */
            }
            if (names.size() == 1 && (names[0] == ":all" || names[0] == ":ALL")) {
                if (modName == "MIME::Base64")
                    names = {"encode_base64","decode_base64",
                             "encode_base64url","decode_base64url"};
                else if (modName == "Digest::MD5")
                    names = {"md5","md5_hex","md5_base64"};
                else if (modName == "Digest::SHA")
                    names = {"sha1","sha1_hex","sha1_base64",
                             "sha256","sha256_hex","sha256_base64",
                             "sha384","sha384_hex","sha384_base64",
                             "sha512","sha512_hex","sha512_base64"};
            }
            for (auto &name : names) {
                if (!name.empty() && name[0] == '\x01') name = name.substr(1);
                if (!name.empty() && name[0] == '$') name = name.substr(1);
                if (name.empty() || name[0] == ':') continue;
                importMap[currentPackage][name] = modName + "::" + name;
            }
            continue;
        }

        /* D113: `use lib "path";` — previously silently ignored (parsed
           as an ordinary unresolvable module `use`, then dropped). Now
           actually prepends `path` to the module search path for the
           rest of this compilation (main script + every module inlined
           from here on, including recursively). */
        if (modName == "lib") {
            for (auto imp : explicitImports) {
                if (!imp.empty() && imp[0] == '\x01') imp = imp.substr(1);
                if (imp.empty()) continue;
                bool already = false;
                for (auto &d : g_extraLibDirs) if (d == imp) { already = true; break; }
                if (!already) g_extraLibDirs.insert(g_extraLibDirs.begin(), imp);
            }
            continue;
        }

        /* D237: `use parent qw(Pod::Simple)` is a pragma, so the real
           parent.pm never runs. That import both loads each base class
           and pushes it onto the caller's @ISA. Do both here: inline a
           base whose .pm is on disk (unless -norequire), then splice
           `our @ISA = (...);` after this use so the existing ISA wiring
           runs in the caller's package. Pod::Text's only link to
           Pod::Simple is this statement. */
        if (modName == "parent") {
            bool norequire = false;
            std::vector<std::string> bases;
            for (auto &raw : explicitImports) {
                std::string t = raw;
                if (!t.empty() && t[0] == '\x01') t = t.substr(1);
                if (t == "-norequire") { norequire = true; continue; }
                if (t.empty() || t[0] == '-' || t[0] == ':') continue;
                bases.push_back(t);
            }
            if (!norequire) {
                std::vector<std::string> searchDirs = {
                    baseDir, baseDir + "/lib", "lib", "lib/lib/perl5", "."
                };
                searchDirs.insert(searchDirs.begin(),
                                  g_extraLibDirs.begin(), g_extraLibDirs.end());
                appendHostIncDirs(searchDirs);
                for (auto &base : bases) {
                    if (PRAGMAS.count(base) || loaded.count(base)) continue;
                    std::string basePath = base;
                    for (char &c : basePath) if (c == ':') c = '/';
                    while (basePath.find("//") != std::string::npos)
                        basePath.replace(basePath.find("//"), 2, "/");
                    basePath += ".pm";
                    for (auto &dir : searchDirs) {
                        std::string fullPath = dir + "/" + basePath;
                        if (access(fullPath.c_str(), R_OK) != 0) continue;
                        loaded.insert(base);
                        std::string src = readFile(fullPath);
                        Lexer modLexer(src, fullPath);
                        auto modToks = modLexer.tokenize();
                        if (!modToks.empty() && modToks.back().kind == TK::EOF_TOK)
                            modToks.pop_back();
                        auto expanded = inlineModules(modToks, dirOf(fullPath), loaded,
                                                      importMap, constMap, parser,
                                                      /*isMainScript=*/false, {});
                        if (!expanded.empty() && expanded.back().kind == TK::EOF_TOK)
                            expanded.pop_back();
                        placeExpanded(std::move(expanded));
                        break;
                    }
                }
            }
            if (!bases.empty()) {
                /* `tokens` is const, so the our @ISA cannot be spliced
                   into the use site. Prepend it in the caller's package.
                   The parser records that package on the decl, and the
                   statement runs before the caller's body. */
                modTokens.push_back({TK::KW_PACKAGE, "package", 0});
                modTokens.push_back({TK::IDENT, currentPackage, 0});
                modTokens.push_back({TK::SEMI, ";", 0});
                modTokens.push_back({TK::KW_OUR, "our", 0});
                modTokens.push_back({TK::ARRAY, "@", 0});
                modTokens.push_back({TK::IDENT, "ISA", 0});
                modTokens.push_back({TK::ASSIGN, "=", 0});
                modTokens.push_back({TK::LPAREN, "(", 0});
                for (size_t bi = 0; bi < bases.size(); bi++) {
                    if (bi) modTokens.push_back({TK::COMMA, ",", 0});
                    modTokens.push_back({TK::STRING, bases[bi], 0});
                }
                modTokens.push_back({TK::RPAREN, ")", 0});
                modTokens.push_back({TK::SEMI, ";", 0});
            }
            continue;
        }

        if (PRAGMAS.count(modName)) continue;

        /* convert Foo::Bar → Foo/Bar.pm */
        std::string modPath = modName;
        for (char &c : modPath) if (c == ':') c = '/';
        while (modPath.find("//") != std::string::npos)
            modPath.replace(modPath.find("//"), 2, "/");
        modPath += ".pm";

        std::vector<std::string> searchDirs = {
            baseDir,
            baseDir + "/lib",
            "lib",
            "lib/lib/perl5",
            "."
        };
        searchDirs.insert(searchDirs.begin(), g_extraLibDirs.begin(), g_extraLibDirs.end());
        appendHostIncDirs(searchDirs);

        /* if module already loaded, only process explicit import list —
           still needs D26-follow-up validation (a second `use Module
           qw(...)` of an already-loaded module with a bogus name must
           fail exactly like the first-load path below does; re-locate
           and re-scan the file for its exports since they weren't
           cached from the first load). */
        if (loaded.count(modName)) {
            if (!explicitImports.empty()) {
                for (auto &dir : searchDirs) {
                    std::string fullPath = dir + "/" + modPath;
                    if (access(fullPath.c_str(), R_OK) != 0) continue;
                    /* D128: transient tokens for export scanning only —
                       never reach the parser, so the file tag is harmless
                       either way. */
                    auto exports =
                        scanExports(Lexer(readFile(fullPath), fullPath).tokenize());
                    auto exportedElsewhere = [&](const std::string &name) {
                        for (auto &tag : {"EXPORT", "EXPORT_OK"}) {
                            auto it = exports.find(tag);
                            if (it == exports.end()) continue;
                            for (auto &n : it->second) if (n == name) return true;
                        }
                        return false;
                    };
                    for (auto &name : explicitImports) {
                        /* `:tag` imports (and runtime-added tags the static
                           scan can't see, e.g. IO::Compress::Base::Common's
                           :Parse, bound via $EXPORT_TAGS{Parse} = ... after
                           %EXPORT_TAGS) are accepted here: the module already
                           loaded once, so its tags are valid by construction.
                           Only a bogus *literal* bareword import is rejected,
                           matching real Exporter's "NAME is not exported". */
                        if (!name.empty() && name[0] == ':') continue;
                        if (!exportedElsewhere(name) && !constMap->count(name)) {
                            throw std::runtime_error("\"" + name + "\" is not exported by the " +
                                                      modName + " module");
                        }
                    }
                    break;
                }
                for (auto &name : explicitImports)
                    importMap[currentPackage][name] = modName + "::" + name;
            }
            continue;
        }

        bool moduleFileFound = false;
        for (auto &dir : searchDirs) {
            std::string fullPath = dir + "/" + modPath;
            if (access(fullPath.c_str(), R_OK) != 0) continue;
            moduleFileFound = true;

            loaded.insert(modName);
            std::string src = readFile(fullPath);
            /* D128: tag this module's tokens with its own file name — see
               the `require` handler above (tryInlineFile) for why. */
            Lexer modLexer(src, fullPath);
            auto modToks = modLexer.tokenize();
            /* strip EOF_TOK so it doesn't terminate the combined stream early */
            if (!modToks.empty() && modToks.back().kind == TK::EOF_TOK)
                modToks.pop_back();
            /* recursively inline modules referenced by this module */
            auto expanded = inlineModules(modToks, dirOf(fullPath), loaded, importMap, constMap, parser,
                                           /*isMainScript=*/false, explicitImports);
            /* strip any EOF_TOK from expanded result too */
            if (!expanded.empty() && expanded.back().kind == TK::EOF_TOK)
                expanded.pop_back();
            /* D112 is fixed in codegen.cpp (package-qualified global
               storage keys) — see the note in the `require` handler
               above for why a token-level block wrap was rejected. */
            placeExpanded(std::move(expanded));

            /* build import map from @EXPORT / explicit list */
            auto exports = scanExports(modToks);
            std::vector<std::string> importList;
            /* Exporter mechanism phase 1b: `:tag` / `:all` import specs.
               Real Perl expands them through Exporter's import() using the
               module's %EXPORT_TAGS (and @EXPORT+@EXPORT_OK for :all). The
               expansion is done HERE, at compile time, matching the
               compile-time-import model everything else already uses. */
            std::vector<std::string> expandedImports;
            bool usedTagExpansion = false;
            {
                auto itTags = exports.find("TAG:all");
                std::vector<std::string> allNames;
                {
                    auto e1 = exports.find("EXPORT");
                    if (e1 != exports.end())
                        allNames.insert(allNames.end(), e1->second.begin(), e1->second.end());
                    auto e2 = exports.find("EXPORT_OK");
                    if (e2 != exports.end())
                        for (auto &n : e2->second)
                            if (std::find(allNames.begin(), allNames.end(), n) == allNames.end())
                                allNames.push_back(n);
                }
                bool allTagDefined = exports.count("TAG:all") != 0;
                for (auto &name : explicitImports) {
                    if (!name.empty() && name[0] == ':') {
                        usedTagExpansion = true;
                        std::string tag = name.substr(1);
                        if (tag == "all") {
                            /* Real Exporter: :all is ONLY special when the
                               module's own %EXPORT_TAGS defines it (verified:
                               a module with @EXPORT but a :all tag over just
                               @EXPORT_OK does NOT pull in @EXPORT names —
                               probed directly against real perl). When
                               :all is NOT defined in %EXPORT_TAGS but the
                               module HAS some %EXPORT_TAGS, real Exporter
                               dies ("is not defined in %EXPORT_TAGS");
                               fall back to the @EXPORT+@EXPORT_OK union
                               ONLY when the module declares no
                               %EXPORT_TAGS at all — the sloppy-module
                               case where real-world scripts expect :all
                               to work anyway. */
                            auto tagIt = exports.find("TAG:all");
                            if (tagIt != exports.end()) {
                                for (auto &n : tagIt->second)
                                    expandedImports.push_back(n);
                            } else if (allTagDefined ||
                                       exports.count("EXPORT") ||
                                       exports.count("EXPORT_OK")) {
                                bool anyTags = false;
                                for (auto &kv : exports)
                                    if (kv.first.rfind("TAG:", 0) == 0) anyTags = true;
                                if (!anyTags) {
                                    for (auto &n : allNames)
                                        expandedImports.push_back(n);
                                } else {
                                    throw std::runtime_error("\"" + name +
                                        "\" is not defined in %EXPORT_TAGS of the " +
                                        modName + " module");
                                }
                            } else {
                                throw std::runtime_error("\"" + name +
                                    "\" is not defined in %EXPORT_TAGS of the " +
                                    modName + " module");
                            }
                        } else if (tag == "DEFAULT") {
                            /* Real Exporter: :DEFAULT is a special keyword
                               (exact uppercase, per Exporter.pm's export_tags),
                               NOT a literal %EXPORT_TAGS key — it always
                               expands to the module's current @EXPORT,
                               regardless of whether the module declares
                               %EXPORT_TAGS or a :DEFAULT key of its own
                               (verified against real perl: `use Foo qw(:DEFAULT)`
                               imports exactly @EXPORT, and lowercase :default is
                               special-less and falls through to the literal-tag
                               lookup below, which dies "not defined" when the
                               module has no lowercase :default key). perlc's
                               generic lookup treated :DEFAULT as a literal key
                               and wrongly threw "not defined in %EXPORT_TAGS". */
                            auto def = exports.find("EXPORT");
                            if (def != exports.end())
                                for (auto &n : def->second)
                                    expandedImports.push_back(n);
                        } else {
                            auto it = exports.find("TAG:" + tag);
                            if (it == exports.end()) {
                                /* tag invisible to the static scan — the
                                   module may bind it at runtime (e.g.
                                   `use Fcntl qw(:mode)`, IO::Compress
                                   `:Parse`), which no static scan of the
                                   source can see. Accept it; the module's
                                   own tag-building is authoritative. */
                                expandedImports.push_back(name);
                            } else {
                                for (auto &n : it->second)
                                    expandedImports.push_back(n);
                            }
                        }
                    } else if (!name.empty() && name[0] == '&') {
                        /* &name form (real Pod::Usage exports qw(&pod2usage)) */
                        expandedImports.push_back(name.substr(1));
                    } else {
                        expandedImports.push_back(name);
                    }
                }
            }
            const std::vector<std::string> &effectiveImports =
                usedTagExpansion ? expandedImports : explicitImports;
            if (!explicitImports.empty()) {
                /* explicit: use Module qw(a b) — import those names.
                   D26 follow-up: validate each requested name is actually
                   in @EXPORT or @EXPORT_OK, matching real Perl's Exporter
                   (confirmed directly: requesting a name that's in
                   neither is a fatal compile-time error, "NAME" is not
                   exported by the Module module — not a runtime warning,
                   since Exporter's import() runs at BEGIN/compile time).
                   Constant names declared via `use constant` inside the
                   module aren't found by scanExports() (it only scans for
                   literal `our @EXPORT[_OK] = ...` arrays) — those are
                   validated separately, inside the module's own recursive
                   inlineModules() call, via the D26 fix's
                   visibleUnqualified/explicitImportNames mechanism, so
                   they're deliberately exempted from this check here to
                   avoid rejecting a valid constant import. Names pulled
                   in by a :tag/:all expansion are validated against the
                   tag's own contents at expansion time above. */
                auto exportedElsewhere = [&](const std::string &name) {
                    for (auto &tag : {"EXPORT", "EXPORT_OK"}) {
                        auto it = exports.find(tag);
                        if (it == exports.end()) continue;
                        for (auto &n : it->second) if (n == name) return true;
                    }
                    if (std::find(effectiveImports.begin(),
                                  effectiveImports.end(), name) !=
                        effectiveImports.end())
                        return true;
                    return false;
                };
                for (auto &name : effectiveImports) {
                    if (!exportedElsewhere(name) && !constMap->count(name)) {
                        throw std::runtime_error("\"" + name + "\" is not exported by the " +
                                                  modName + " module");
                    }
                }
                importList = effectiveImports;
            } else {
                /* no list: use @EXPORT by default */
                auto it = exports.find("EXPORT");
                if (it != exports.end()) importList = it->second;
            }
            for (auto &name : importList)
                importMap[currentPackage][name] = modName + "::" + name;

            break;
        }

        /* D113: a `use Some::Module;` that resolves to neither a known
           perlc built-in (PRAGMAS, checked above) nor an actual .pm file
           anywhere in the search path used to be silently dropped —
           the exact mechanism that let three completely-unimplemented
           modules (Getopt::Long/Data::Dumper/File::Basename) go
           unnoticed until a human manually diffed output. Now a hard
           compile error, matching real Perl's "Can't locate Foo/Bar.pm
           in @INC". Deliberately scoped to "::"-qualified names only —
           a handful of one-word pragmas (see PRAGMAS above) are still
           accepted-but-not-fully-modeled rather than risking false
           positives on pragma-shaped names this pass doesn't know about. */
        if (!moduleFileFound && modName.find("::") != std::string::npos) {
            std::string incList;
            for (auto &d : searchDirs) incList += (incList.empty() ? "" : " ") + d;
            throw std::runtime_error("Can't locate " + modPath +
                                      " in @INC (searched: " + incList + ")");
        }
    }

    /* prepend constant sub definitions */
    if (!constToks.empty()) {
        modTokens.insert(modTokens.begin(), constToks.begin(), constToks.end());
    }

    if (modTokens.empty()) return tokens;

    /* combined: [module tokens + const defs] + synthetic "package main;" + [main tokens] */
    std::vector<Token> result = std::move(modTokens);
    result.push_back({TK::KW_PACKAGE, "package", 0});
    result.push_back({TK::IDENT,      "main",    0});
    result.push_back({TK::SEMI,       ";",       0});
    result.insert(result.end(), tokens.begin(), tokens.end());
    return result;
}

/* Check if the token stream represents a complete statement (ends with semicolon at depth 0) */
static bool isCompleteStatement(const std::vector<Token> &toks) {
    int depth = 0;
    for (size_t i = 0; i < toks.size(); i++) {
        if (toks[i].kind == TK::LPAREN || toks[i].kind == TK::LBRACE || toks[i].kind == TK::LBRACKET)
            depth++;
        else if (toks[i].kind == TK::RPAREN || toks[i].kind == TK::RBRACE || toks[i].kind == TK::RBRACKET)
            depth--;
        else if (depth == 0 && toks[i].kind == TK::SEMI)
            return true;
    }
    return false;
}

/* REPL removed. */


static void usage(const char *prog) {
    std::cerr << "Usage: " << prog << " [options] <file.pl>\n"
              << "Options:\n"
              << "  -o <out>    Output file (default: a.out)\n"
              << "  --emit-ir   Emit LLVM IR (.ll) instead of compiling\n"
              << "  --emit-bc   Emit LLVM bitcode (.bc)\n"
              << "  --do-lib    Emit a do-FILE-loadable shared library instead of an\n"
              << "              executable (internal use — invoked by perl_do_file() at\n"
              << "              runtime to implement `do FILE`, D24)\n"
              << "  --eval-lib  Like --do-lib, plus bind outer `my` cells from the eval pad\n"
              << "              (internal use — invoked by perl_eval_string())\n"
              << "  -O[level]   Codegen/link level 0-5 (default: 0; bare -O means 1). Only\n"
              << "              sets the clang link level — the emitted IR is identical at\n"
              << "              every level\n"
              << "  -v          Verbose\n"
              << "  -pm         Download and install missing Perl modules via cpanm\n"
              << "  -I<dir>     Add <dir> to the module search path (also: PERL5LIB, use lib)\n"
              << "  -g          Generate debugging symbols\n"
              << "  -flto       Force the LTO link (runtime as cached -O2 bitcode so hot leaf\n"
              << "              runtime ops inline into the generated code; slower link,\n"
              << "              faster binary). Default on at -O2+. At -O0 the runtime ships\n"
              << "              as prebuilt -O2 objects; PERLC_NO_PREBUILT_RT=1 links it from\n"
              << "              source instead (full -O0 binary)\n"
              << "  -noflto     Force off the LTO link (also where it is the default at -O2+)\n"
              << "  --mini-gmp  Confirm mini-gmp is used for Math::BigInt (default; no external GMP)\n";
}

int main(int argc, char **argv) {
    /* LLVM initialization is done in a separate TU (llvm_support.cpp)
       that is compiled with full LLVM headers.  This keeps the main driver
       TU from seeing Orc/ADT headers directly, avoiding the incomplete
       iterator errors on this host. */
    perlc_llvm_early_init(&argc, &argv);

    std::string inputFile;
    std::string outputFile = "a.out";
    bool emitIR = false, emitBC = false, verbose = false, installPM = false, debugSymbols = false;
    bool doLib = false, evalLib = false;
    int optLevel = 0;  /* default -O0: only the clang link level differs; the
                          emitted IR is byte-identical at every level (see
                          docs §2 "Where the -O levels live") */

    /* D113: PERL5LIB (colon-separated) is honored the same way real perl
       honors it — prepended to the module search path. */
    if (const char *p5lib = getenv("PERL5LIB")) {
        std::string s(p5lib);
        size_t start = 0;
        while (start <= s.size()) {
            size_t colon = s.find(':', start);
            std::string dir = (colon == std::string::npos) ? s.substr(start)
                                                             : s.substr(start, colon - start);
            if (!dir.empty()) g_extraLibDirs.push_back(dir);
            if (colon == std::string::npos) break;
            start = colon + 1;
        }
    }

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--emit-ir"))      emitIR = true;
        else if (!strcmp(argv[i], "--emit-bc")) emitBC = true;
        else if (!strcmp(argv[i], "--do-lib"))  doLib = true;
        else if (!strcmp(argv[i], "--eval-lib")) { doLib = true; evalLib = true; }
        else if (!strcmp(argv[i], "--mini-gmp")) {
            /* D97: mini-gmp is always compiled into the runtime — this flag
               is a no-op (mini-gmp is the only backend), accepted for
               compatibility and to document the choice.  System GMP is not
               linked, so Math::BigInt always uses mini-gmp. */
            verbose = true;
        }
        else if (!strcmp(argv[i], "-v"))        verbose = true;
        else if (!strcmp(argv[i], "-pm"))       installPM = true;
        else if (!strcmp(argv[i], "-flto") || strcmp(argv[i], "-flto=full") == 0 ||
                 strcmp(argv[i], "-flto=thin") == 0)
            setenv("PERLC_LTO", strcmp(argv[i], "-flto=thin") == 0 ? "thin" : "1", 1);
        else if (strcmp(argv[i], "-noflto") == 0 || strcmp(argv[i], "--no-lto") == 0)
            setenv("PERLC_NO_LTO", "1", 1);
        else if (!strcmp(argv[i], "-g"))         debugSymbols = true;
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) outputFile = argv[++i];
        else if (!strcmp(argv[i], "-I") && i + 1 < argc) g_extraLibDirs.push_back(argv[++i]);
        else if (strncmp(argv[i], "-I", 2) == 0 && argv[i][2] != '\0')
            g_extraLibDirs.push_back(argv[i] + 2);
        else if (strncmp(argv[i], "-O", 2) == 0) {
            if (argv[i][2] == '\0') {
                optLevel = 1;
            } else {
                optLevel = atoi(argv[i] + 2);
                if (optLevel < 0 || optLevel > 5) {
                    std::cerr << "Invalid optimization level: " << optLevel << " (must be 0-5)\n";
                    return 1;
                }
            }
        }
        else if (argv[i][0] != '-')             inputFile = argv[i];
        else { usage(argv[0]); return 1; }
    }

    if (inputFile.empty()) { usage(argv[0]); return 1; }

    /* read source */
    std::ifstream f(inputFile);
    if (!f) { std::cerr << "Cannot open: " << inputFile << "\n"; return 1; }
    std::ostringstream buf; buf << f.rdbuf();
    std::string src = buf.str();

    try {
        /* lex */
        /* D128: the main file's name is registered and stamped onto its
           tokens so a parse error can distinguish "in the main script"
           from "inside an inlined module" (whose tokens carry their own
           registered names from inlineModules()). */
        Lexer lexer(src, inputFile);
        auto tokens = lexer.tokenize();
        /* D128: the main file's registered tag — main-script parse errors
           keep the legacy "Parse error line N:" format by comparing the
           erroring token's tag against this pointer. */
        const char *mainFileTag = lexer.sourceName();

        if (verbose) {
            std::cerr << "[tokens]\n";
            for (auto &t : tokens)
                std::cerr << "  " << t.line << "\t" << t.text << "\n";
        }

        /* install missing modules if -pm flag was specified */
        if (installPM) {
            if (!installMissingModules(tokens, dirOf(inputFile))) {
                std::cerr << "Module installation failed. Cannot continue.\n";
                return 1;
            }
            /* re-lex after installing modules (in case new files were added) */
            Lexer lexer2(src, inputFile);
            tokens = lexer2.tokenize();
            mainFileTag = lexer2.sourceName();
        }

        /* inline any 'use Module' files before parsing; build import map */
        std::set<std::string> loaded;
        std::map<std::string, std::map<std::string,std::string>> importMap;
        std::map<std::string,NodePtr> constMap;
        /* create a dummy parser first (will be rebuilt after inlining) */
        std::vector<Token> dummyTokens;
        Parser parser(std::move(dummyTokens));
        auto expanded = inlineModules(tokens, dirOf(inputFile), loaded, importMap, &constMap, &parser);

        /* parse */
        parser = Parser(std::move(expanded));
        {
            std::map<std::string,std::string> protoMap;
            /* perlc emulates several subs as BUILTINS under their own native
               module namespace (List::MoreUtils::one, Try::Tiny::try, ...).
               The arity prototype seeded here (e.g. "&@", a required list
               arg) is only valid for those native-module subs — it must NOT
               leak onto an unrelated user sub that merely SHARES the short
               name via `use Other::Module qw(one)`, where real Perl aliases
               the user's own sub into the caller (shadowing any builtin)
               and the arity is the user sub's, not a required list. Gate the
               prototype on the imported sub's qualified name living in the
               expected module namespace. */
            auto seedProto = [&](const std::string &shortN, const std::string &qual) {
                auto amp = [](const std::string &b) {
                    static const std::set<std::string> a = {
                        "try","catch","finally",
                        "firstidx","first_index","lastidx","last_index",
                        "onlyidx","only_index","indexes","apply",
                        "after","after_incl","before","before_incl",
                        "firstval","first_value","lastval","last_value",
                        "firstres","first_result","lastres","last_result",
                        "onlyval","only_value","part","any","all","none",
                        "notall","one","pairwise","insert_after","true","false",
                        "pairmap","pairgrep","pairfirst","reductions",
                    };
                    return a.count(b);
                };
                std::string bare = shortN;
                if (!amp(bare)) return;
                if (qual.rfind("List::Util::", 0) == 0) {   /* D299f */
                    protoMap[shortN] = protoMap[qual] = "&@";
                    return;
                }
                /* arity prototype applies only to the native-module builtin
                   (Try::Tiny for try/catch/finally, List::MoreUtils for the
                   rest); a same-named sub imported from any other module
                   shadows the builtin and must keep its own (unknown-at-
                   compile-time) arity, so assign no builtin proto. */
                std::string ns =
                    (bare == "try" || bare == "catch" || bare == "finally")
                        ? "Try::Tiny::" : "List::MoreUtils::";
                if (qual.rfind(ns, 0) != 0) return;
                protoMap[shortN] = (bare == "try" || bare == "catch" ||
                                    bare == "finally") ? "&;@" : "&@";
                protoMap[qual] = protoMap[shortN];
            };
            /* nested importMap: a package's entries hold only that
               package's own imports, so walk every package's names
               to seed native-module arity prototypes once each. */
            for (auto &pkg : importMap)
                for (auto &kv : pkg.second) seedProto(kv.first, kv.second);
            static const char *ansiConsts[] = {
                "CLEAR","RESET","BOLD","DARK","FAINT","ITALIC","UNDERLINE",
                "BLACK","RED","GREEN","YELLOW","BLUE","MAGENTA","CYAN","WHITE",
                "BRIGHT_RED","BRIGHT_GREEN","BRIGHT_YELLOW","BRIGHT_BLUE",
                "ON_BLACK","ON_RED","ON_GREEN","ON_YELLOW","ON_BLUE","ON_MAGENTA",
                "ON_CYAN","ON_WHITE", NULL
            };
            /* D154: no "" prototype — the real constants take a list
               (`print BOLD "text"` is BOLD("text") → code . "text"). */
            (void)ansiConsts;
            parser.setProtoMap(std::move(protoMap));
        }
        parser.setImportMap(std::move(importMap));
        parser.setConstMap(std::move(constMap));
        /* D128: parse errors keep the legacy main-script format only when
           the erroring token belongs to the main file; tokens tagged with
           any other registered file report that file's own name+line. */
        parser.setMainFileTag(mainFileTag);
        auto ast = parser.parseProgram();

        /* codegen */
        CodeGen cg(debugSymbols, optLevel);
        if (lexer.hasDataSection()) cg.setDataSection(lexer.dataSection());
        cg.setEnglishEnabled(parser.getEnglishEnabled());
        {   /* D299d: `#!perl -w` turns on warnings everywhere ($^W) */
            bool dashW = false;
            if (src.rfind("#!", 0) == 0) {
                std::string first = src.substr(0, src.find('\n'));
                if (first.find("perl") != std::string::npos) {
                    std::istringstream fs(first.substr(first.find("perl")));
                    std::string w;
                    fs >> w;   /* the interpreter word */
                    while (fs >> w)
                        if (w.size() > 1 && w[0] == '-' && w[1] != '-' &&
                            w.find('w') != std::string::npos && w.find('W') == std::string::npos)
                            dashW = true;
                }
            }
            cg.setGlobalWarnings(dashW);
        }
        cg.setThreadsShared(parser.getThreadsShared());
        cg.setAutodieEnabled(parser.getAutodieEnabled());
        cg.setOpenStdUtf8(parser.getOpenStdUtf8());
        cg.setIncDirs(g_extraLibDirs);
        cg.setRequiredModules(std::vector<std::string>(loaded.begin(), loaded.end()));
        cg.compile(*ast, inputFile, doLib, evalLib);

        if (emitIR) {
            std::string irFile = outputFile == "a.out"
                ? inputFile.substr(0, inputFile.rfind('.')) + ".ll"
                : outputFile;
            cg.writeIR(irFile);
            std::cerr << "IR written to " << irFile << "\n";
            return 0;
        }
        if (emitBC) {
            std::string bcFile = outputFile == "a.out"
                ? inputFile.substr(0, inputFile.rfind('.')) + ".bc"
                : outputFile;
            cg.writeBC(bcFile);
            std::cerr << "BC written to " << bcFile << "\n";
            return 0;
        }

        /* emit IR to temp file, then use clang to link */
        std::string tmpIR = "/tmp/_perlc_" + std::to_string(getpid()) + ".ll";
        std::string rtObj  = "/tmp/_perlc_rt_" + std::to_string(getpid()) + ".o";

        cg.writeIR(tmpIR);

        /* find runtime.c relative to the compiler binary; also record the
           compiler binary's own absolute path (D24: baked into every
           compiled executable via PERLC_SELF_PATH so perl_do_file() can
           re-invoke this same perlc binary at runtime to compile a
           do-FILE target into a loadable shared library). */
        std::string rtSrc, selfPath;
        {
            /* try to find runtime.c next to the perlc binary */
            char self[1024] = {};
            ssize_t len = readlink("/proc/self/exe", self, sizeof(self)-1);
            if (len > 0) {
                selfPath = std::string(self, len);
                std::string dir = selfPath;
                auto sl = dir.rfind('/');
                if (sl != std::string::npos) dir = dir.substr(0, sl);
                rtSrc = dir + "/src/runtime.c";
            }
        }
        if (rtSrc.empty() || access(rtSrc.c_str(), R_OK) != 0)
            rtSrc = "src/runtime.c";  /* fallback: CWD */
        /* D97: mini-gmp source — compiled alongside runtime.c for Math::BigInt.
           Look for it in the same directory as runtime.c. */
        std::string mgmpSrc;
        {
            auto sl = rtSrc.rfind('/');
            std::string dir = (sl != std::string::npos) ? rtSrc.substr(0, sl) : ".";
            mgmpSrc = dir + "/mini-gmp.c";
        }
        if (mgmpSrc.empty() || access(mgmpSrc.c_str(), R_OK) != 0)
            mgmpSrc = "src/mini-gmp.c";  /* fallback: CWD */
        std::string nstSrc;
        {
            auto sl = rtSrc.rfind('/');
            std::string dir = (sl != std::string::npos) ? rtSrc.substr(0, sl) : ".";
            nstSrc = dir + "/native_stdlib.c";
        }
        if (nstSrc.empty() || access(nstSrc.c_str(), R_OK) != 0)
            nstSrc = "src/native_stdlib.c";
        if (selfPath.empty()) selfPath = "perlc";  /* fallback: hope it's on $PATH */

        if (doLib) {
            /* D24: `do FILE`-loadable shared library. Deliberately does NOT
               compile/link runtime.c at all — its perl_* symbol references
               stay undefined in this .so and are resolved at dlopen() time
               against the *loading* process's own already-linked runtime
               (which must have been compiled with -rdynamic, see below).
               This is what makes the do'd file share the same runtime
               state (method dispatch table, $@, PV allocator, etc.) as
               the program that do'd it, instead of getting an isolated
               second copy of every runtime global. */
            std::string cmd = "clang-22 -O" + std::to_string(optLevel) +
                               " -march=native -Wno-atomic-alignment -shared -fPIC";
            if (debugSymbols) cmd += " -g";
            cmd += " " + tmpIR;
            cmd += " -o " + outputFile + " 2>&1";
            if (verbose) std::cerr << "[link] " << cmd << "\n";
            int rc = system(cmd.c_str());
            unlink(tmpIR.c_str());
            if (rc != 0) { std::cerr << "Link failed\n"; return 1; }
            if (verbose) std::cerr << "do-lib written to " << outputFile << "\n";
            return 0;
        }

        /* String-eval (JIT) removed; eval EXPR sets $@ and returns undef. */

        /* LTO + prebuilt-runtime asset cache (perf round-1 item 1 and
           round-2 E3): the three runtime sources are compiled ONCE into a
           small asset cache next to the sources, then linked into every
           user binary instead of a fresh per-compile source build. Assets
           are keyed by (basename, size, mtime, self-path); concurrent perlc
           processes share the cache safely via atomic renames. Two flavors
           with independent keys and pruning:

           "lto-bc" — clang -O2 -flto -c → .bc, used by the LTO link: the
             link's LTO pipeline re-optimizes and inlines the small hot leaf
             runtime functions (alloc, clone, free, num_*, array_get_ref, ...)
             into the generated code. Measured: fibn -34%, nb/reg -9..12%,
             mbs -3% (docs/optimization_findings_2026-11-04.md §4). Default
             ON at -O2+ (round-2 item 5), opt-in `-flto` at -O1, -noflto /
             PERLC_NO_LTO=1 opts out; PERLC_LTO=thin selects the
             summary-based pipeline (cheap links, weaker inlining). Warm
             full-LTO link cost: +6..7 s per compile on call-dense programs.
             D24 soundness: PERLC_SELF_PATH is baked into the bitcode by the
             asset build itself — a plain -D on the link line never reaches
             pre-compiled bitcode/IR inputs, so linking only with the define
             on the command line silently fell back to bare "perlc"
             (do-FILE self-reinvocation resolved through $PATH).
           "o2-obj" — clang -O2 [-g] -march=native -c → .o, the E3
             mixed-level link (round-2 queue item 3, default at -O0): the
             generated IR still compiles in the same fast -O0 pass, but the
             runtime ships pre-optimized — measured ~2x faster -O0 runtimes
             with unchanged compile time. PERLC_NO_PREBUILT_RT=1 links the
             runtime from source at -O0 (full -O0 binary for
             debug-into-the-runtime / miscompile-repro workflows).
           D259: the cache key is a content hash of that translation unit
           (the .c file and every quoted header reachable from it) plus a
           hash of the clang recipe (flags, PERLC_SELF_PATH, clang-22's
           version string). Size and mtime are not part of the key: a
           same-size rewrite, a restored timestamp, or an edit to
           runtime.h / config_data.h / native_constants.h selects a new
           asset. tests/d259_asset_sync.sh. */
        /* Compiler builds carrying the Phase-0 gap detector (`make TRACE=1`)
           skip the cache entirely: the runtime objects must be compiled with
           -DPERLC_GAP_TRACE, which describes the compiler build, not the
           produced binary. */
        bool gapTraceBuild = false;
#if defined(PERLC_GAP_TRACE)
        gapTraceBuild = true;
#endif
        const char *ltoEnv = getenv("PERLC_LTO");
        bool ltoEnvOff = ltoEnv && (!*ltoEnv || !strcmp(ltoEnv, "0") ||
                                    !strcmp(ltoEnv, "off"));
        bool ltoEnvOn = ltoEnv && *ltoEnv && !ltoEnvOff;
        const char *noLtoEnv = getenv("PERLC_NO_LTO");
        bool noLtoOn = noLtoEnv && *noLtoEnv && strcmp(noLtoEnv, "0") != 0;
        const char *npEnv = getenv("PERLC_NO_PREBUILT_RT");
        bool noPrebuilt = npEnv && *npEnv && strcmp(npEnv, "0") != 0;
        bool useLto = optLevel >= 1 && !gapTraceBuild && !noLtoOn && !ltoEnvOff &&
                      (optLevel >= 2 || ltoEnvOn);
        bool usePrebuiltRt = optLevel == 0 && !gapTraceBuild && !noPrebuilt;
        const char *ltoFlavor = ltoEnv;   /* "thin" selects the thin pipeline */
        /* FNV-1a of the self path — PERLC_SELF_PATH is baked into the cached
           assets, so it must be part of the key. */
        std::string spHex;
        {
            uint64_t h = 1469598103934665603ULL;
            for (unsigned char c : selfPath) { h ^= c; h *= 0x100000001b3ULL; }
            char spHexBuf[17];
            snprintf(spHexBuf, sizeof(spHexBuf), "%016llx", (unsigned long long)h);
            spHex = spHexBuf;
        }
        /* Same spelling the from-source link line uses (D24): the
           backslash-escapes survive as \" so the -D macro expands to a C
           string literal. */
        std::string selfDefine =
            " -DPERLC_SELF_PATH=\"\\\"" + selfPath + "\\\"\"";
        auto runtimeAssetFor = [&](const std::string &src, const char *flavor,
                                   bool withG) -> std::string {
            struct stat st;
            if (::stat(src.c_str(), &st) != 0) return src;
            auto slash = src.rfind('/');
            std::string dir = (slash == std::string::npos) ? "." : src.substr(0, slash);
            std::string base = (slash == std::string::npos) ? src : src.substr(slash + 1);
            std::string cacheDir = dir + "/.perlc_lto_cache";
            ::mkdir(cacheDir.c_str(), 0755);
            bool isLto = !strcmp(flavor, "lto-bc");
            /* Flags are the asset recipe. The same string is hashed into
               the key and passed to clang, so a flag edit cannot reuse an
               object built with the previous recipe. */
            std::ostringstream flags;
            flags << "clang-22 -O2";
            if (isLto)
                flags << " -flto";
            else
                flags << (withG ? " -g" : "") << " -march=native -Wno-atomic-alignment";
            flags << selfDefine;
            std::string flagStr = flags.str();
            uint64_t recipeHash = 1469598103934665603ULL;
            fnvMixStr(recipeHash, flagStr);
            fnvMixStr(recipeHash, clang22VersionStamp());
            uint64_t tuHash = 1469598103934665603ULL;
            std::unordered_set<std::string> seen;
            hashTranslationUnit(src, tuHash, seen);
            char tuHex[17], recipeHex[17];
            snprintf(tuHex, sizeof(tuHex), "%016llx", (unsigned long long)tuHash);
            snprintf(recipeHex, sizeof(recipeHex), "%016llx",
                     (unsigned long long)recipeHash);
            std::ostringstream key;
            key << base << "." << tuHex << "." << recipeHex << "." << spHex << ".v3";
            /* Distinct tails per (flavor, -g) so a stale asset of one flavor
               is never pruned by a rebuild of the other: ".o2.o" is not a
               suffix of ".o2.g.o" nor vice versa. */
            std::string suffix = isLto ? ".bc" : (withG ? ".o2.g.o" : ".o2.o");
            std::string cached = cacheDir + "/" + key.str() + suffix;
            struct stat cst;
            if (::stat(cached.c_str(), &cst) == 0 && access(cached.c_str(), R_OK) == 0)
                return cached;
            /* Build once; atomic rename so concurrent perlc processes can
               share the cache safely. The LTO pipeline re-optimizes the
               bitcode at the link's -O level. */
            std::string tmp = cacheDir + "/._" + key.str() + ".tmp" + suffix +
                              "." + std::to_string(getpid());
            std::ostringstream c;
            c << flagStr << " -c " << src << " -o " << tmp << " 2>/dev/null";
            if (system(c.str().c_str()) != 0 || rename(tmp.c_str(), cached.c_str()) != 0) {
                unlink(tmp.c_str());
                return src;   /* fall back to from-source linking */
            }
            /* Prune superseded versions of the same base file — per flavor
               (and per -g state), never across them; skip in-flight tmp
               files of concurrent processes (leading dot). */
            if (DIR *d = opendir(cacheDir.c_str())) {
                std::string thisFile = cached.substr(cached.rfind('/') + 1);
                std::string prefix = base + ".";
                while (struct dirent *e = readdir(d)) {
                    std::string nm = e->d_name;
                    if (nm == thisFile || nm.empty() || nm[0] == '.') continue;
                    if (nm.compare(0, prefix.size(), prefix) == 0 &&
                        nm.size() > suffix.size() &&
                        nm.compare(nm.size() - suffix.size(), suffix.size(), suffix) == 0)
                        unlink((cacheDir + "/" + nm).c_str());
                }
                closedir(d);
            }
            return cached;
        };
        std::string rtIn, mgIn, nstIn;
        if (useLto) {
            rtIn  = runtimeAssetFor(rtSrc,   "lto-bc", false);
            mgIn  = runtimeAssetFor(mgmpSrc, "lto-bc", false);
            nstIn = runtimeAssetFor(nstSrc,  "lto-bc", false);
        } else if (usePrebuiltRt) {
            rtIn  = runtimeAssetFor(rtSrc,   "o2-obj", debugSymbols);
            mgIn  = runtimeAssetFor(mgmpSrc, "o2-obj", debugSymbols);
            nstIn = runtimeAssetFor(nstSrc,  "o2-obj", debugSymbols);
        } else {
            rtIn = rtSrc; mgIn = mgmpSrc; nstIn = nstSrc;
        }

        std::string cmd = "clang-22 -O" + std::to_string(optLevel);
        if (useLto && ltoFlavor && !strcmp(ltoFlavor, "thin"))
            cmd += " -flto=thin";
        else if (useLto)
            cmd += " -flto";
        cmd += " -march=native"
                " -Wno-atomic-alignment -rdynamic"
                " -DPERLC_SELF_PATH=\"\\\"" + selfPath + "\\\"\"";
         if (debugSymbols) cmd += " -g";
#if defined(PERLC_GAP_TRACE)
         /* Phase-0: propagate the gap-detector instrumentation into the
             compiled binary.  Only emitted when perlc itself was built with
             -DPERLC_GAP_TRACE; even then PERLC_GAPS must be set at run time
             (see runtime.c), so a perlc built without the define produces a
             user binary with zero instrumentation cost. */
         cmd += " -DPERLC_GAP_TRACE";
#endif
         cmd += " " + tmpIR + " " + rtIn + " " + mgIn + " " + nstIn;
         cmd += " -o " + outputFile + " -lm -lpcre2-8 -lsqlite3 -latomic -ldl -lcrypto 2>&1";
        if (verbose) std::cerr << "[link] " << cmd << "\n";

        int rc = system(cmd.c_str());
        unlink(tmpIR.c_str());
        if (rc != 0) { std::cerr << "Link failed\n"; return 1; }

        if (verbose) std::cerr << "Binary written to " << outputFile << "\n";

    /* Register runtime cleanup so valgrind reports zero leaks. */
    std::atexit(perl_cleanup);

    } catch (const std::exception &e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
