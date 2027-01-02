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
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include "config_data.h"   /* $Config{KEY} in a `use if` condition */
#include "native_subs.h"   /* D300: defined &M::f for native modules */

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

/* --debug: compile-time module-load tracing to stderr. Set by the --debug
   flag; read by traceModuleLoad() at each point where a .pm file is located
   and inlined (use / require / use-base). Gives the dependency tree a build
   actually walked, which is the first thing to check when a compiled binary
   misbehaves or a module never shows up. */
static bool g_traceModules = false;

/* Print one module-load trace line to stderr when --debug is on. `kind` is
   the trigger (use / require / base); `path` is the resolved .pm file (empty
   for a not-found); `outcome` describes what happened ("inlined", "not
   found", ...). Empty path/outcome are omitted. */
static void traceModuleLoad(const char *kind, const std::string &modName,
                            const std::string &path, const char *outcome) {
    if (!g_traceModules) return;
    std::cerr << "[perlc:module] " << kind << ' ' << modName;
    if (!path.empty()) std::cerr << " -> " << path;
    if (outcome && outcome[0]) std::cerr << " (" << outcome << ')';
    std::cerr << '\n';
}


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
        const std::vector<Token> &toks, size_t pos, size_t end,
        const std::map<std::string, std::vector<std::string>> &arrDefs = {})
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
                /* D363: `@arrayname` — a reference to another array in the
                   same module (Autom4te::General's
                   `@EXPORT = (@export_vars, @export_subs, ...)`). Resolve it
                   to that array's qw contents instead of collecting the
                   array's own name as an export. */
                if (toks[pos].kind == TK::ARRAY && pos + 1 < end &&
                    toks[pos + 1].kind == TK::IDENT) {
                    auto it = arrDefs.find(toks[pos + 1].text);
                    if (it != arrDefs.end())
                        words.insert(words.end(), it->second.begin(), it->second.end());
                    pos += 2;
                    continue;
                }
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
            /* an unparenthesised list: `use M 'a', 'b'` (and what
               `use if COND, M => 'a', 'b'` becomes) imports every name */
            for (pos++; pos < end; pos++) {
                TK k = toks[pos].kind;
                if (k == TK::COMMA || k == TK::FATARROW) continue;
                if (k == TK::QWORDS) {
                    std::istringstream ss(toks[pos].text);
                    std::string q; while (ss >> q) words.push_back(stripExportSigil(q));
                    continue;
                }
                if (k != TK::IDENT && k != TK::STRING) break;
                std::string x = stripExportSigil(toks[pos].text);
                if (!x.empty() && x[0] == '\x01') x = x.substr(1);
                words.push_back(x);
            }
            return words;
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
        "Config","Mojo::Base","Mojo::Util",
        "Exporter","Carp","POSIX","Scalar::Util",
        "List::Util","Data::Dumper","overload",
        "constant",
        "Math::BigInt","Math::BigInt::GMP","Math::BigFloat",
        "Math::BigRat","bignum","bigint","Math::BigInt::Calc",
        "File::Copy","File::Path","File::Find","File::Temp","Text::Wrap",
        "Storable","JSON::PP","JSON","Cpanel::JSON::XS","Time::Piece","Time::Seconds",
        "Text::CSV","Text::CSV_PP","Text::CSV_XS","Hash::Util","Hash::Util::FieldHash",
        "Try::Tiny","List::MoreUtils","Term::ANSIColor","Encode",
        "Pod::Usage","Sub::Util",
        "FindBin","Symbol","IPC::Open2","IPC::Open3",
        "IO::Handle","IO::File","IO::Socket","IO::Socket::INET","IO::Socket::IP",
        "Socket","MIME::Base64","Digest::MD5","Digest::SHA","Mojo::Util",
        "Getopt::Std","Text::ParseWords","File::Compare","File::stat",
        "English","if","experimental","PerlIO","PerlIO::scalar",
        "HTTP::Tiny","version","autodie",
        "Term::ReadLine","CGI","MIME::QuotedPrint","Digest","Text::Tabs",
        "FileHandle","IO::Seekable","IO::Pipe","IO::Select","IO::Poll","IO::Socket::UNIX","IO::Zlib",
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

/* A module that defines its *own* import() owns its namespace: the
   requested name is handled by that import(), not by @EXPORT/@EXPORT_OK,
   so perlc must not reject it as "not exported" (this is exactly what
   breaks Mojo::Base's -base/-strict/-signatures/base-class flags, which
   are not @EXPORT names. A custom import is a `sub import` anywhere in
   the file (even inside a BEGIN block), matching real Exporter's
   "a module's own import() is authoritative". */
static bool hasCustomImport(const std::vector<Token> &toks)
{
    for (size_t i = 0; i + 1 < toks.size(); i++)
        if (toks[i].kind == TK::KW_SUB &&
            toks[i + 1].kind == TK::IDENT &&
            toks[i + 1].text == "import")
            return true;
    return false;
}

/* Per-module cache of hasCustomImport(): computed once per module name
   per perlc invocation (zero-cost hash lookup thereafter), keyed by the
   module name so the re-tokenize in the loaded-branch below doesn't
   re-scan. */
static std::set<std::string> g_hasCustomImport;

 /* Packages that consumed `use Mojo::Base -base` (or a base-class flag):
    they own Mojo::Base's `has`/`attr`, so the statement rewrite below turns
    their `has 'x'` / `has 'x' => V` lines into compiled accessor subs. Set by
    the Mojo::Base use-handler below; read by the has-rewrite at the tail of
    inlineModules(). perlc cannot build a perl closure from runtime source, so
    `has` must expand at compile time (see docs/mojo_metaprogramming_plan.md). */
 static std::set<std::string> g_mojoBasePkgs;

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
    /* D363 pre-pass: capture `my/our @arrayname = qw(...)` definitions so a
       computed `@EXPORT = (@a, @b, ...)` list (Autom4te::General) can be
       resolved by extractQw's @arrayname arm. Only a direct qw RHS is
       captured; other RHS forms leave the array unresolved (as before). */
    std::map<std::string, std::vector<std::string>> arrDefs;
    for (size_t i = 0; i + 2 < toks.size(); i++) {
        size_t base = i;
        if (toks[base].kind == TK::KW_MY || toks[base].kind == TK::KW_OUR) base++;
        if (base >= toks.size() || toks[base].kind != TK::ARRAY) continue;
        if (base + 1 >= toks.size()) continue;
        std::string arrName = toks[base + 1].text;
        if (arrName == "EXPORT" || arrName == "EXPORT_OK") continue;
        size_t j = base + 2;
        while (j < toks.size() && toks[j].kind != TK::ASSIGN && toks[j].kind != TK::SEMI) j++;
        if (j >= toks.size() || toks[j].kind != TK::ASSIGN) continue;
        j++;
        if (j < toks.size() && toks[j].kind == TK::QWORDS) {
            std::istringstream ss(toks[j].text);
            std::string w;
            std::vector<std::string> names;
            while (ss >> w) names.push_back(stripExportSigil(w));
            arrDefs[arrName] = names;
        }
    }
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
        /* #11: a computed list — Archive::Tar::Constant's
           `@EXPORT = Archive::Tar::Constant->_list_consts(__PACKAGE__)`
           returns the subs with an empty prototype, i.e. its constants.
           For a call perlc cannot evaluate, export the module's
           `use constant` names. */
        bool computed = false;
        for (size_t q = j; q < end; q++)
            if (toks[q].kind == TK::ARROW ||
                (toks[q].kind == TK::IDENT && q + 1 < end && toks[q + 1].kind == TK::LPAREN))
                { computed = true; break; }
        if (computed) {
            std::vector<std::string> names;
            for (size_t q = 0; q + 2 < toks.size(); q++) {
                if (toks[q].kind != TK::KW_USE || toks[q + 1].text != "constant") continue;
                if (toks[q + 2].kind == TK::IDENT) { names.push_back(toks[q + 2].text); continue; }
                if (toks[q + 2].kind != TK::LBRACE) continue;
                int d = 0;
                for (size_t r = q + 2; r < toks.size(); r++) {
                    TK k = toks[r].kind;
                    if (k == TK::LBRACE || k == TK::LPAREN || k == TK::LBRACKET) d++;
                    else if (k == TK::RBRACE || k == TK::RPAREN || k == TK::RBRACKET) { if (--d == 0) break; }
                    else if (d == 1 && k == TK::IDENT && r + 1 < toks.size() &&
                             toks[r + 1].kind == TK::FATARROW) names.push_back(toks[r].text);
                }
            }
            result[arrName] = names;
            continue;
        }
        result[arrName] = extractQw(toks, j, end, arrDefs);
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

/* ── use if: the condition, evaluated at compile time ──────────────────
   `use if COND, MODULE => ARGS` runs COND at BEGIN time in perl too, so
   evaluating it while perlc compiles is perl's own timing. Values that
   are fixed for a perlc build are exact: `$]` (5.044000), `$^V`
   (v5.44.0, compared as a version object), `$^O` ("linux"),
   `$Config{KEY}` after `use Config` (the host perl's table,
   config_data.h), `use constant` values, `defined &NAME` for a sub
   defined earlier in the file, and `eval { require MODULE; 1 }` (true
   when perlc has the module natively or finds it on the search path).
   Values of the machine running the build are read then and frozen into
   the binary: `$ENV{NAME}` and the file tests -e -f -d -r -w -x -s -z
   -l. `-t`, other variables, and calls are not evaluated: perlc warns
   and treats the condition as false. The operators are perl's: `!`
   `not` `&&` `||` `//` `and` `or` `xor` `?:`, numeric and string
   comparisons, `=~`/`!~` against a literal pattern, arithmetic, `.`,
   `x`, and `do { }` (leading pragma statements are skipped). */
static std::map<std::string, std::vector<Token>> g_constTokens;

/* D300: names `defined &NAME` finds for native modules: "M::f" for every
   sub of a native module the program uses (perl's own list, from
   native_subs.h), and "Pkg::f" for every native function imported into
   Pkg. Filled by inlineModules; the parser and the runtime read it. */
static std::set<std::string> g_nativeDefined;
/* D301: each g_nativeDefined name -> the module function it is ("P::max"
   -> "List::Util::max"), for the code-value wrappers */
static std::map<std::string, std::string> g_nativeTarget;

static const PerlcNativeSubs *nativeSubsFor(const std::string &mod) {
    for (const auto &r : perlc_native_subs)
        if (mod == r.mod) return &r;
    return nullptr;
}

static std::set<std::string> splitWords(const char *s) {
    std::set<std::string> out;
    std::istringstream in(s ? s : "");
    std::string w;
    while (in >> w) out.insert(w);
    return out;
}

/* perl's %EXPORT_TAGS{tag} for a native module, from native_subs.h */
static bool nativeTagNames(const std::string &mod, const std::string &tag,
                           std::vector<std::string> &out) {
    const PerlcNativeSubs *r = nativeSubsFor(mod);
    if (!r) return false;
    std::string t = r->tags, key = tag + "=";
    size_t a = 0;
    while (a < t.size()) {
        size_t b = t.find(';', a);
        if (b == std::string::npos) b = t.size();
        if (t.compare(a, key.size(), key) == 0) {
            std::istringstream in(t.substr(a + key.size(), b - a - key.size()));
            std::string w;
            while (in >> w) out.push_back(w);
            return true;
        }
        a = b + 1;
    }
    return false;
}

/* `use MOD LIST` of a native module in package pkg. */
static void recordNativeUse(const std::string &pkg, const std::string &mod,
                            const std::vector<std::string> &explicitImports,
                            bool emptyImportList) {
    const PerlcNativeSubs *r = nativeSubsFor(mod);
    if (!r) return;
    std::set<std::string> subs = splitWords(r->subs);
    for (auto &f : subs) {
        g_nativeDefined.insert(mod + "::" + f);
        g_nativeTarget[mod + "::" + f] = mod + "::" + f;
    }
    if (emptyImportList) return;
    std::vector<std::string> names;
    auto addWords = [&](const std::string &ws) {
        for (auto &w : splitWords(ws.c_str())) names.push_back(w);
    };
    if (explicitImports.empty()) addWords(r->exports);
    for (std::string n : explicitImports) {
        if (!n.empty() && n[0] == '\x01') n = n.substr(1);
        if (!n.empty() && n[0] == '&') n = n.substr(1);
        if (n.empty()) continue;
        if (n[0] == ':') {
            std::string tag = n.substr(1);
            std::vector<std::string> tagNames;
            if (nativeTagNames(mod, tag, tagNames))
                names.insert(names.end(), tagNames.begin(), tagNames.end());
            else if (tag == "DEFAULT") addWords(r->exports);
            continue;
        }
        names.push_back(n);
    }
    for (auto n : names) {
        if (!n.empty() && n[0] == '&') n = n.substr(1);
        if (subs.count(n)) {
            g_nativeDefined.insert(pkg + "::" + n);
            g_nativeTarget[pkg + "::" + n] = mod + "::" + n;
        }
    }
}

struct CondVal {
    enum Kind { Undef, Num, Str, Ver } kind = Undef;
    double num = 0.0;
    std::string str;          /* Str: the string; Num: its perl string if fixed ($]) */
    std::vector<long> ver;    /* Ver: $^V */
    bool vstr = false;        /* Str holding a v-string literal (ver = its parts) */

    static CondVal undef() { return CondVal(); }
    static CondVal n(double d) { CondVal v; v.kind = Num; v.num = d; return v; }
    static CondVal s(std::string x) { CondVal v; v.kind = Str; v.str = std::move(x); return v; }
    static CondVal b(bool t) { return t ? n(1) : s(""); }

    std::string toStr() const {
        switch (kind) {
        case Undef: return "";
        case Str: return str;
        case Ver: {
            std::string r = "v";
            for (size_t i = 0; i < ver.size(); i++) r += (i ? "." : "") + std::to_string(ver[i]);
            return r;
        }
        case Num:
            if (!str.empty()) return str;
            if (std::isinf(num)) return num > 0 ? "Inf" : "-Inf";
            if (std::isnan(num)) return "NaN";
            char buf[64]; snprintf(buf, sizeof buf, "%.15g", num); return buf;
        }
        return "";
    }
    double toNum() const {
        switch (kind) {
        case Undef: return 0;
        case Num: return num;
        case Ver: { double d = 0, m = 1; for (long p : ver) { d += p * m; m /= 1000; } return d; }
        case Str: {
            const char *c = str.c_str();
            while (*c == ' ' || *c == '\t' || *c == '\n') c++;
            const char *q = c;
            if (*q == '+' || *q == '-') q++;
            if (!(isdigit((unsigned char)*q) || (*q == '.' && isdigit((unsigned char)q[1]))))
                return 0;  /* no hex, inf or nan: perl's numeric prefix */
            return strtod(c, nullptr);
        }
        }
        return 0;
    }
    bool truthy() const {
        if (kind == Undef) return false;
        if (kind == Num) return num != 0;
        if (kind == Ver) return true;
        return !str.empty() && str != "0";
    }
};

/* A version object's comparison (version.pm overloads <=> and cmp alike):
   the other side as a dotted version (v-string, "v5.10", "5.10.1") or a
   decimal one ("5.010" → 5.10.0). */
static std::vector<long> condVersionParts(const CondVal &v) {
    if (v.kind == CondVal::Ver || v.vstr) return v.ver;
    std::string s = v.toStr();
    std::vector<long> parts;
    bool dotted = !s.empty() && s[0] == 'v';
    if (dotted) s = s.substr(1);
    if (!dotted && std::count(s.begin(), s.end(), '.') >= 2) dotted = true;
    if (dotted) {
        std::stringstream ss(s); std::string part;
        while (std::getline(ss, part, '.')) parts.push_back(strtol(part.c_str(), nullptr, 10));
    } else {
        size_t dot = s.find('.');
        parts.push_back(strtol(s.substr(0, dot).c_str(), nullptr, 10));
        if (dot != std::string::npos) {
            std::string frac = s.substr(dot + 1);
            while (frac.size() % 3) frac += '0';
            for (size_t k = 0; k < frac.size(); k += 3)
                parts.push_back(strtol(frac.substr(k, 3).c_str(), nullptr, 10));
        }
    }
    while (parts.size() < 3) parts.push_back(0);
    return parts;
}

static int condVersionCmp(const CondVal &a, const CondVal &b) {
    std::vector<long> x = condVersionParts(a), y = condVersionParts(b);
    size_t n = std::max(x.size(), y.size());
    x.resize(n, 0); y.resize(n, 0);
    for (size_t i = 0; i < n; i++)
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

struct UseIfFolder {
    const std::vector<Token> *T = nullptr;
    size_t p = 0, end = 0;
    bool bad = false;          /* something perlc does not evaluate */
    int skipping = 0;          /* inside a short-circuited operand */
    std::string why;           /* what it was, for the warning */
    bool haveConfig = false;   /* `use Config` came earlier */
    std::string pkg = "main";  /* the package the statement is in */
    std::function<bool(const std::string &)> subDefined;
    std::function<bool(const std::string &)> moduleAvailable;
    int depth = 0;             /* constant expansion depth */

    const Token &tok() const { return (*T)[p]; }
    bool at(TK k) const { return p < end && (*T)[p].kind == k; }
    bool atWord(const char *w) const {
        return p < end && (*T)[p].kind == TK::IDENT && (*T)[p].text == w;
    }
    /* A syntax perlc does not follow: stop. */
    CondVal fail(const std::string &what) {
        if (!bad) { bad = true; why = what; }
        p = end;
        return CondVal::undef();
    }
    /* A value perlc cannot know at compile time. Parsing continues (the
       caller has stepped past it); it only matters if it is used, so a
       short-circuited operand (`$^O eq 'MSWin32' && $Win32::VERSION`)
       does not make the condition unevaluable — perl never runs it. */
    CondVal unknown(const std::string &what) {
        if (!skipping && !bad) { bad = true; why = what; }
        return CondVal::undef();
    }
    /* Step over `$name`, `$name{..}`, `$name[..]`, `$x->{..}` ... */
    void skipGroup() {
        int d = 0;
        do {
            if (at(TK::LBRACE) || at(TK::LBRACKET) || at(TK::LPAREN)) d++;
            else if (at(TK::RBRACE) || at(TK::RBRACKET) || at(TK::RPAREN)) d--;
            p++;
        } while (p < end && d > 0);
    }
    void skipVariable() {
        if (at(TK::SCALAR) && tok().text == "$" && p + 1 < end) p += 2; else p++;
        for (;;) {
            if (at(TK::ARROW)) { p++; if (at(TK::IDENT)) p++; continue; }
            if (at(TK::LBRACE) || at(TK::LBRACKET) || at(TK::LPAREN)) { skipGroup(); continue; }
            break;
        }
    }

    /* The whole condition: every token must be used. */
    CondVal evalAll() {
        CondVal v = lowOr();
        if (!bad && p < end) fail("'" + tok().text + "'");
        return v;
    }

    CondVal lowOr() {
        CondVal l = lowAnd();
        while (!bad && (at(TK::KW_OR) || atWord("xor"))) {
            bool isXor = at(TK::IDENT); p++;
            if (isXor) { CondVal r = lowAnd(); l = CondVal::b(l.truthy() != r.truthy()); continue; }
            if (l.truthy()) { skipOperand([&] { lowAnd(); }); continue; }
            l = lowAnd();
        }
        return l;
    }
    CondVal lowAnd() {
        CondVal l = lowNot();
        while (!bad && at(TK::KW_AND)) {
            p++;
            if (!l.truthy()) { skipOperand([&] { lowNot(); }); continue; }
            l = lowNot();
        }
        return l;
    }
    CondVal lowNot() {
        if (at(TK::KW_NOT)) { p++; return CondVal::b(!lowNot().truthy()); }
        return ternary();
    }
    /* A short-circuited operand is still parsed (to find where it ends),
       but whatever it reads is not evaluated, so it cannot make the
       condition unevaluable — perl never runs it either. */
    template <class F> void skipOperand(F f) { skipping++; f(); skipping--; }
    CondVal ternary() {
        CondVal c = orOr();
        if (bad || !at(TK::QUESTION)) return c;
        p++;
        CondVal a, b;
        if (c.truthy()) { a = ternary(); }
        else skipOperand([&] { ternary(); });
        if (!at(TK::COLON)) return fail("'?' without ':'");
        p++;
        if (!c.truthy()) b = ternary();
        else skipOperand([&] { ternary(); });
        return c.truthy() ? a : b;
    }
    CondVal orOr() {
        CondVal l = andAnd();
        while (!bad && (at(TK::OR2) || at(TK::DEFINED_OR))) {
            bool dor = at(TK::DEFINED_OR); p++;
            bool keep = dor ? l.kind != CondVal::Undef : l.truthy();
            if (keep) { skipOperand([&] { andAnd(); }); continue; }
            l = andAnd();
        }
        return l;
    }
    CondVal andAnd() {
        CondVal l = bitOr();
        while (!bad && at(TK::AND2)) {
            p++;
            if (!l.truthy()) { skipOperand([&] { bitOr(); }); continue; }
            l = bitOr();
        }
        return l;
    }
    CondVal bitOr() {
        CondVal l = bitAnd();
        while (!bad && (at(TK::OR) || at(TK::CARET))) {
            bool x = at(TK::CARET); p++;
            CondVal r = bitAnd();
            uint64_t a = (uint64_t)(int64_t)l.toNum(), b = (uint64_t)(int64_t)r.toNum();
            l = CondVal::n((double)(x ? (a ^ b) : (a | b)));
        }
        return l;
    }
    CondVal bitAnd() {
        CondVal l = equality();
        while (!bad && at(TK::AND)) {
            p++;
            CondVal r = equality();
            l = CondVal::n((double)((uint64_t)(int64_t)l.toNum() & (uint64_t)(int64_t)r.toNum()));
        }
        return l;
    }
    static int sgn(double a, double b) { return a < b ? -1 : (a > b ? 1 : 0); }
    int cmpNum(const CondVal &a, const CondVal &b) {
        if (a.kind == CondVal::Ver || b.kind == CondVal::Ver) return condVersionCmp(a, b);
        return sgn(a.toNum(), b.toNum());
    }
    int cmpStr(const CondVal &a, const CondVal &b) {
        if (a.kind == CondVal::Ver || b.kind == CondVal::Ver) return condVersionCmp(a, b);
        int c = a.toStr().compare(b.toStr());
        return c < 0 ? -1 : (c > 0 ? 1 : 0);
    }
    CondVal equality() {
        CondVal l = relational();
        while (!bad) {
            if (at(TK::EQ) || at(TK::NE) || at(TK::SPACESHIP)) {
                TK k = tok().kind; p++;
                CondVal r = relational();
                if (bad) break;
                bool nan = std::isnan(l.toNum()) || std::isnan(r.toNum());
                int c = cmpNum(l, r);
                if (k == TK::SPACESHIP) l = nan ? CondVal::undef() : CondVal::n(c);
                else l = CondVal::b(k == TK::EQ ? (!nan && c == 0) : (nan || c != 0));
            } else if (atWord("eq") || atWord("ne") || atWord("cmp")) {
                std::string w = tok().text; p++;
                CondVal r = relational();
                if (bad) break;
                int c = cmpStr(l, r);
                if (w == "cmp") l = CondVal::n(c);
                else l = CondVal::b(w == "eq" ? c == 0 : c != 0);
            } else break;
        }
        return l;
    }
    CondVal relational() {
        CondVal l = shift();
        while (!bad) {
            if (at(TK::LT) || at(TK::GT) || at(TK::LE) || at(TK::GE)) {
                TK k = tok().kind; p++;
                CondVal r = shift();
                if (bad) break;
                if (std::isnan(l.toNum()) || std::isnan(r.toNum())) { l = CondVal::b(false); continue; }
                int c = cmpNum(l, r);
                l = CondVal::b(k == TK::LT ? c < 0 : k == TK::GT ? c > 0 : k == TK::LE ? c <= 0 : c >= 0);
            } else if (atWord("lt") || atWord("gt") || atWord("le") || atWord("ge")) {
                std::string w = tok().text; p++;
                CondVal r = shift();
                if (bad) break;
                int c = cmpStr(l, r);
                l = CondVal::b(w == "lt" ? c < 0 : w == "gt" ? c > 0 : w == "le" ? c <= 0 : c >= 0);
            } else break;
        }
        return l;
    }
    CondVal shift() {
        CondVal l = additive();
        while (!bad && (at(TK::LSHIFT) || at(TK::RSHIFT))) {
            TK k = tok().kind; p++;
            CondVal r = additive();
            uint64_t a = (uint64_t)(int64_t)l.toNum(); int64_t b = (int64_t)r.toNum();
            l = CondVal::n((double)(b >= 64 || b <= -64 ? 0 : k == TK::LSHIFT ? a << b : a >> b));
        }
        return l;
    }
    CondVal additive() {
        CondVal l = multiplicative();
        while (!bad && (at(TK::PLUS) || at(TK::MINUS) || at(TK::DOT))) {
            TK k = tok().kind; p++;
            CondVal r = multiplicative();
            if (k == TK::DOT) l = CondVal::s(l.toStr() + r.toStr());
            else l = CondVal::n(k == TK::PLUS ? l.toNum() + r.toNum() : l.toNum() - r.toNum());
        }
        return l;
    }
    CondVal multiplicative() {
        CondVal l = bind();
        while (!bad && (at(TK::STAR) || at(TK::SLASH) || at(TK::PERCENT) || atWord("x"))) {
            TK k = tok().kind; p++;
            CondVal r = bind();
            if (bad) break;
            if (k == TK::IDENT) {
                std::string out, s = l.toStr();
                for (long c = (long)r.toNum(); c > 0; c--) out += s;
                l = CondVal::s(out);
            } else if (k == TK::STAR) l = CondVal::n(l.toNum() * r.toNum());
            else if (r.toNum() == 0) return fail(k == TK::SLASH ? "division by zero" : "modulus zero");
            else if (k == TK::SLASH) l = CondVal::n(l.toNum() / r.toNum());
            else {
                int64_t a = (int64_t)l.toNum(), b = (int64_t)r.toNum();
                int64_t m = a % b; if (m != 0 && ((m < 0) != (b < 0))) m += b;
                l = CondVal::n((double)m);
            }
        }
        return l;
    }
    CondVal bind() {
        CondVal l = unary();
        while (!bad && (at(TK::BIND) || at(TK::NBIND))) {
            bool neg = at(TK::NBIND); p++;
            if (!at(TK::REGEX)) return fail("a pattern that is not a literal");
            std::string raw = tok().text; p++;
            size_t sep = raw.rfind('\x01');
            std::string pat = sep == std::string::npos ? raw : raw.substr(0, sep);
            std::string flags = sep == std::string::npos ? "" : raw.substr(sep + 1);
            if (pat.find('$') != std::string::npos && pat.back() != '$')
                return fail("an interpolated pattern");
            uint32_t opts = 0;
            for (char f : flags) {
                if (f == 'i') opts |= PCRE2_CASELESS;
                else if (f == 'm') opts |= PCRE2_MULTILINE;
                else if (f == 's') opts |= PCRE2_DOTALL;
                else if (f == 'x') opts |= PCRE2_EXTENDED;
                else return fail(std::string("the /") + f + " flag");
            }
            int err; PCRE2_SIZE off;
            pcre2_code *re = pcre2_compile((PCRE2_SPTR)pat.c_str(), pat.size(), opts, &err, &off, nullptr);
            if (!re) return fail("pattern /" + pat + "/");
            pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, nullptr);
            std::string subj = l.toStr();
            int rc = pcre2_match(re, (PCRE2_SPTR)subj.c_str(), subj.size(), 0, 0, md, nullptr);
            pcre2_match_data_free(md); pcre2_code_free(re);
            l = CondVal::b((rc >= 0) != neg);
        }
        return l;
    }
    CondVal unary() {
        if (at(TK::NOT)) { p++; return CondVal::b(!unary().truthy()); }
        if (at(TK::MINUS)) {
            p++; CondVal v = unary();
            if (v.kind == CondVal::Str && !v.str.empty() && isalpha((unsigned char)v.str[0]))
                return CondVal::s("-" + v.str);
            return CondVal::n(-v.toNum());
        }
        if (at(TK::PLUS)) { p++; return unary(); }
        if (at(TK::TILDE)) { p++; return CondVal::n((double)~(uint64_t)(int64_t)unary().toNum()); }
        if (at(TK::FILETEST)) return fileTest();
        if (at(TK::KW_DEFINED)) {
            p++;
            bool paren = at(TK::LPAREN); if (paren) p++;
            CondVal r;
            if (at(TK::AND)) {   /* defined &NAME */
                p++;
                if (!at(TK::IDENT)) return fail("defined & on an expression");
                std::string name = tok().text; p++;
                r = CondVal::b(subDefined && subDefined(name));
            } else {
                CondVal v = additive();
                r = CondVal::b(v.kind != CondVal::Undef);
            }
            if (paren) { if (!at(TK::RPAREN)) return fail("defined("); p++; }
            return r;
        }
        if (at(TK::KW_EXISTS)) {
            p++;
            bool paren = at(TK::LPAREN); if (paren) p++;
            bool found = false;
            if (!hashElem(found)) {
                skipVariable();
                if (paren) { if (!at(TK::RPAREN)) return fail("exists("); p++; }
                return unknown("exists on something other than $ENV{...} or $Config{...}");
            }
            if (paren) { if (!at(TK::RPAREN)) return fail("exists("); p++; }
            return CondVal::b(found);
        }
        return power();
    }
    CondVal power() {
        CondVal l = primary();
        if (!bad && at(TK::STAR_STAR)) {
            p++;
            CondVal r = unary();
            return CondVal::n(std::pow(l.toNum(), r.toNum()));
        }
        return l;
    }
    CondVal fileTest() {
        std::string op = tok().text; p++;
        if (op == "t") {
            skipping++;
            if (!at(TK::COMMA) && !at(TK::FATARROW) && p < end) unary();
            skipping--;
            return unknown("-t (a terminal test has no build-time answer)");
        }
        CondVal f = unary();
        if (bad) return f;
        std::string path = f.toStr();
        struct stat st;
        bool isLink = op == "l";
        int rc = isLink ? lstat(path.c_str(), &st) : stat(path.c_str(), &st);
        if (rc != 0) return CondVal::undef();
        switch (op[0]) {
        case 'e': return CondVal::b(true);
        case 'f': return CondVal::b(S_ISREG(st.st_mode));
        case 'd': return CondVal::b(S_ISDIR(st.st_mode));
        case 'l': return CondVal::b(S_ISLNK(st.st_mode));
        case 'r': return CondVal::b(access(path.c_str(), R_OK) == 0);
        case 'w': return CondVal::b(access(path.c_str(), W_OK) == 0);
        case 'x': return CondVal::b(access(path.c_str(), X_OK) == 0);
        case 'z': return CondVal::b(st.st_size == 0);
        case 's': return st.st_size ? CondVal::n((double)st.st_size) : CondVal::b(false);
        }
        return fail("-" + op);
    }
    /* `$ENV{K}` / `$Config{K}` with p at the `$`. On success sets found
       (key present) and returns true; v gets the value. */
    bool hashElem(bool &found, CondVal *v = nullptr) {
        if (!(at(TK::SCALAR) && tok().text == "$" && p + 1 < end &&
              (*T)[p + 1].kind == TK::IDENT && p + 2 < end && (*T)[p + 2].kind == TK::LBRACE))
            return false;
        std::string var = (*T)[p + 1].text;
        if (var.rfind("main::", 0) == 0) var = var.substr(6);
        else if (var.rfind("::", 0) == 0) var = var.substr(2);
        if (var != "ENV" && var != "Config") return false;
        size_t save = p;
        auto no = [&] { p = save; return false; };
        p += 3;
        std::string key;
        if (at(TK::IDENT)) key = tok().text;
        else if (at(TK::STRING)) {
            key = tok().text;
            if (!key.empty() && key[0] == '\x01') {
                key = key.substr(1);
                if (key.find_first_of("$@\\") != std::string::npos) return no();
            }
        } else return no();
        p++;
        if (!at(TK::RBRACE)) return no();
        p++;
        if (var == "ENV") {
            const char *e = getenv(key.c_str());
            found = e != nullptr;
            if (v) *v = e ? CondVal::s(e) : CondVal::undef();
        } else {
            found = false;
            if (haveConfig)
                for (int k = 0; k < perlc_config_pairs_n; k++)
                    if (key == perlc_config_pairs[k].key) {
                        found = true;
                        if (v) *v = CondVal::s(perlc_config_pairs[k].value);
                        break;
                    }
            if (!found && v) *v = CondVal::undef();
        }
        return true;
    }
    /* Statements of a do/eval block up to the matching `}`; returns the
       last value. `require MODULE` fails the block (undef) when the module
       is not available; pragma statements are skipped. */
    CondVal block(bool isEval) {
        CondVal last = CondVal::undef();
        while (!bad && p < end && !at(TK::RBRACE)) {
            if (at(TK::SEMI)) { p++; continue; }
            if (at(TK::KW_USE) || atWord("no")) {
                while (p < end && !at(TK::SEMI) && !at(TK::RBRACE)) p++;
                continue;
            }
            if (at(TK::KW_REQUIRE)) {
                p++;
                if (!(at(TK::IDENT) || at(TK::STRING) || at(TK::INT) || at(TK::FLOAT)))
                    return fail("require of an expression");
                std::string m = tok().text; TK mk = tok().kind; p++;
                if (mk == TK::INT || mk == TK::FLOAT) { last = CondVal::n(1); continue; }
                if (!m.empty() && m[0] == '\x01') m = m.substr(1);
                if (m.size() > 3 && m.compare(m.size() - 3, 3, ".pm") == 0) {
                    m = m.substr(0, m.size() - 3);
                    for (size_t k; (k = m.find('/')) != std::string::npos; ) m.replace(k, 1, "::");
                }
                bool ok = moduleAvailable && moduleAvailable(m);
                if (!ok) {
                    if (!isEval) { unknown("require of a module perlc does not find"); continue; }
                    int d = 0;   /* the eval dies: skip to its `}` */
                    while (p < end && !(d == 0 && at(TK::RBRACE))) {
                        if (at(TK::LBRACE)) d++; else if (at(TK::RBRACE)) d--;
                        p++;
                    }
                    if (at(TK::RBRACE)) p++;
                    return CondVal::undef();
                }
                last = CondVal::n(1);
                continue;
            }
            last = lowOr();
        }
        if (!at(TK::RBRACE)) return fail("an unterminated block");
        p++;
        return last;
    }
    CondVal primary() {
        if (p >= end) return fail("a missing operand");
        const Token &t = tok();
        switch (t.kind) {
        case TK::LPAREN: {
            p++;
            if (at(TK::RPAREN)) { p++; return CondVal::undef(); }
            CondVal v = lowOr();
            if (!at(TK::RPAREN)) return fail("a list");
            p++;
            return v;
        }
        case TK::INT: case TK::FLOAT: {
            p++;
            std::string s = t.text;
            s.erase(std::remove(s.begin(), s.end(), '_'), s.end());
            if (s.size() > 1 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
                return CondVal::n((double)strtoull(s.c_str() + 2, nullptr, 16));
            if (s.size() > 1 && s[0] == '0' && (s[1] == 'b' || s[1] == 'B'))
                return CondVal::n((double)strtoull(s.c_str() + 2, nullptr, 2));
            if (t.kind == TK::INT && s.size() > 1 && s[0] == '0')
                return CondVal::n((double)strtoull(s.c_str(), nullptr, 8));
            return CondVal::n(strtod(s.c_str(), nullptr));
        }
        case TK::STRING: {
            p++;
            std::string s = t.text;
            if (s.empty() || s[0] != '\x01') return CondVal::s(s);
            s = s.substr(1);
            if (s == "$]") return CondVal::s("5.044000");
            if (s == "$^O") return CondVal::s("linux");
            if (s.find_first_of("$@\\") != std::string::npos)
                return fail("an interpolated string");
            return CondVal::s(s);
        }
        case TK::SCALAR: {
            if (t.text == "^O") { p++; return CondVal::s("linux"); }
            if (t.text == "]") { p++; CondVal v = CondVal::n(5.044); v.str = "5.044000"; return v; }
            if (t.text == "^V") { p++; CondVal v; v.kind = CondVal::Ver; v.ver = {5, 44, 0}; return v; }
            bool found; CondVal v;
            if (hashElem(found, &v)) return v;
            std::string name = t.text == "$" && p + 1 < end ? (*T)[p + 1].text : t.text;
            skipVariable();
            return unknown("$" + name);
        }
        case TK::KW_DO: case TK::KW_EVAL: {
            bool isEval = t.kind == TK::KW_EVAL; p++;
            if (!at(TK::LBRACE)) return fail(isEval ? "eval of a string" : "do FILE");
            p++;
            return block(isEval);
        }
        case TK::IDENT: {
            /* v-string: v5.10.1 lexes as IDENT v5, DOT, FLOAT 10.1 */
            if (t.text.size() > 1 && t.text[0] == 'v' &&
                std::all_of(t.text.begin() + 1, t.text.end(), ::isdigit)) {
                CondVal v = CondVal::s("");
                v.vstr = true;
                std::string dotted = t.text.substr(1);
                p++;
                while (at(TK::DOT) && p + 1 < end &&
                       ((*T)[p + 1].kind == TK::INT || (*T)[p + 1].kind == TK::FLOAT)) {
                    dotted += "." + (*T)[p + 1].text;
                    p += 2;
                }
                std::stringstream ss(dotted); std::string part;
                while (std::getline(ss, part, '.')) {
                    long n = strtol(part.c_str(), nullptr, 10);
                    v.ver.push_back(n);
                    if (n < 0x80) v.str += (char)n;
                    else return fail("a v-string above v127");
                }
                return v;
            }
            auto it = g_constTokens.end();
            if (t.text.find("::") == std::string::npos)
                it = g_constTokens.find(pkg + "::" + t.text);
            if (it == g_constTokens.end()) it = g_constTokens.find(t.text);
            if (it == g_constTokens.end() && t.text.rfind("main::", 0) == 0)
                it = g_constTokens.find(t.text.substr(6));
            if (it != g_constTokens.end()) {
                p++;
                if (at(TK::LPAREN) && p + 1 < end && (*T)[p + 1].kind == TK::RPAREN) p += 2;
                if (depth > 8) return fail("a constant defined in terms of itself");
                UseIfFolder sub = *this;
                sub.T = &it->second; sub.p = 0; sub.end = it->second.size();
                sub.bad = false; sub.depth = depth + 1;
                CondVal v = sub.evalAll();
                if (sub.bad) return fail("constant " + t.text + " (" + sub.why + ")");
                return v;
            }
            /* a call or a bareword */
            p++;
            if (at(TK::LPAREN)) skipGroup();
            return unknown("'" + t.text + "'");
        }
        default:
            return fail("'" + t.text + "'");
        }
    }
};

/* Inline `use Module` by prepending module tokens.
   Also builds importMap (short → qualified) from @EXPORT and explicit import lists.
   Pragmas (strict/warnings/feature/parent/base/Exporter/Carp/POSIX/Scalar::Util etc)
   are handled or skipped.  Returns combined token list. */
/* ── Mojo::Base `has` / `attr` compile-time expansion (mojolicious proof) ──────
   perlc cannot build a perl closure from runtime source (see
   docs/mojo_metaprogramming_plan.md), so `has`/`attr` — which in real perl
   install a per-attribute accessor closure via Mojo::Base::attr → monkey_patch
   — are expanded HERE, at compile time, into compiled accessor subs. The
   accessors are placed where the `has` statement was (so they land in the
   owning package's scope, exactly the way the parser would have placed a
   hand-written `sub name { ... }`), and perlc already dispatches `$obj->name`
   to the compiled `name` sub registered in the object's package.

   The accessor bodies match Mojo::Base::attr's exact per-attr arms
   (Mojo/Base.pm:52-90). Getter returns the stored value when @_ == 1; setter
   stores shift and returns the invocant ($self), which is the fluent-chaining
   contract (`$c->age(4)->name`). Three default flavours, mirroring attr's
   `ref $value` / `defined $value` / neither arms:
     * no default  -> return $self->{NAME} unless @_; ...
     * constant    -> return exists ... ? ... : (... = DEFAULT) unless @_; ...
     * code ref    -> same but ... = __mojo_default__NAME($self) if @_ == 1,
                      with a separate `sub __mojo_default__NAME { <body> }`
                      emitted alongside (the closure perl would have captured).
*/

/* Build the compiled accessor for ONE attribute NAME. If hasDefault and
   isCodeDefault the accessor references a __mojo_default__NAME closure that the
   caller emits separately. Re-lexes the generated source so the token stream
   matches a hand-written sub exactly. */
static std::vector<Token> makeMojoAccessor(const std::string &name,
                                           const std::string &defaultExpr,
                                           bool hasDefault,
                                           bool isCodeDefault)
{
    std::string body;
    if (isCodeDefault) {
        body = "sub " + name + " { my $self = shift;"
               " return exists $self->{" + name + "}"
               " ? $self->{" + name + "}"
               " : ($self->{" + name + "} = __mojo_default__" + name + "($self))"
               " unless @_;"
               " $self->{" + name + "} = shift; $self; }";
    } else if (hasDefault) {
        body = "sub " + name + " { my $self = shift;"
               " return exists $self->{" + name + "}"
               " ? $self->{" + name + "}"
               " : ($self->{" + name + "} = " + defaultExpr + ")"
               " unless @_;"
               " $self->{" + name + "} = shift; $self; }";
    } else {
        body = "sub " + name + " { my $self = shift;"
               " return $self->{" + name + "} unless @_;"
               " $self->{" + name + "} = shift; $self; }";
    }
    std::vector<Token> toks = Lexer(body).tokenize();
    if (!toks.empty() && toks.back().kind == TK::EOF_TOK) toks.pop_back();
    return toks;
}

/* Rewrite all `has`/`attr` statements in g_mojoBasePkgs packages inside the
   assembled token stream `result` (in place). For each recognized statement
   the original tokens up to and including the terminating `;` are replaced by
   the compiled accessor sub(s) from makeMojoAccessor(). Statements that cannot
   be classified (unknown attr-name shape or unclassifiable default) are left
   untouched, preserving pre-existing behaviour for out-of-scope cases. */
static void rewriteMojoHas(std::vector<Token> &result)
{
    if (g_mojoBasePkgs.empty()) return;   /* nothing to do */

    std::vector<Token> out;
    out.reserve(result.size());
    std::string pkg = "main";
    size_t k = 0;
    while (k < result.size()) {
        Token &t = result[k];

        if (t.kind == TK::KW_PACKAGE && k + 1 < result.size() &&
            result[k + 1].kind == TK::IDENT) {
            pkg = result[k + 1].text;
            out.push_back(t);
            out.push_back(result[k + 1]);
            k += 2;
            continue;
        }

        /* statement-start `has`/`attr` in a Mojo::Base package: the previous
           emitted token is a statement separator (or we are at stream start).
           This rejects e.g. `$obj->has` / a bareword-in-expression, where the
           name is not an attribute declaration. */
        bool stmtStart = out.empty() || out.back().kind == TK::SEMI ||
                         out.back().kind == TK::LBRACE ||
                         out.back().kind == TK::RBRACE;
        if (stmtStart && t.kind == TK::IDENT &&
            (t.text == "has" || t.text == "attr") &&
            g_mojoBasePkgs.count(pkg) > 0) {

            /* find the statement-terminating `;` at bracket depth 0, and any
               top-level `=>` separating the attr-name(s) from the default. */
            int depth = 0;
            size_t semiIdx = result.size();
            size_t arrowIdx = std::string::npos;
            for (size_t p = k + 1; p < result.size(); p++) {
                TK knd = result[p].kind;
                if (knd == TK::LPAREN || knd == TK::LBRACE || knd == TK::LBRACKET) depth++;
                else if (knd == TK::RPAREN || knd == TK::RBRACE || knd == TK::RBRACKET) depth--;
                else if (knd == TK::SEMI && depth == 0) { semiIdx = p; break; }
                /* The FIRST top-level `=>` separates the attr name(s) from the
                   default; anything after it is an option (`has parent => undef,
                   weak => 1`). Taking the LAST one made `weak => 1`'s `1` the
                   "default", so the emitted accessor stored/returned 1 for an
                   unset attribute (the Mojolicious::Routes::Route `parent`
                   bug). `=>` inside a default's sub/hash body sits at depth
                   >= 1 and is never seen here. */
                else if (knd == TK::FATARROW && depth == 0 && arrowIdx == std::string::npos) arrowIdx = p;
            }
            if (semiIdx == result.size()) { out.push_back(t); k++; continue; }

            /* An attr name may be lexed as a KEYWORD: perlc's lexer makes
               `format` TK::KW_FORMAT (format/write support), so
               `has format => sub {...}` (Mojo/Log.pm) missed the
               STRING/IDENT-only name scan below, fell through as
               "unclassifiable", and the parser then died on the `=>`.
               Real perl's `has` takes any bareword name. Accept any
               identifier-shaped token (letters/digits/underscore, leading
               letter); punctuation/number/operator tokens stay rejected.
               makeMojoAccessor's `sub <name> { ... }` re-lexes such names
               fine (verified: `sub format { ... }` parses). */
            auto isNameTok = [](const Token &tk) {
                if (tk.kind == TK::STRING || tk.kind == TK::IDENT) return true;
                if (tk.text.empty()) return false;
                if (!isalpha((unsigned char)tk.text[0]) && tk.text[0] != '_') return false;
                for (char c : tk.text)
                    if (!isalnum((unsigned char)c) && c != '_') return false;
                return true;
            };

            /* names span = [k+1, arrowIdx or semiIdx) */
            size_t namesEnd = (arrowIdx != std::string::npos) ? arrowIdx : semiIdx;
            size_t valStart = (arrowIdx != std::string::npos) ? arrowIdx + 1 : std::string::npos;

            bool ok = false;
            std::vector<std::string> names;
            std::string defaultExpr;      /* non-empty only for a constant default */
            bool hasDefault = false, isCodeDefault = false;
            size_t codeBodyStart = 0, codeBodyEnd = 0;  /* code-default body token range */

            if (result[k + 1].kind == TK::LBRACKET) {
                /* array-of-names: has ['a','b'] / [qw(a b)] => V -> one
                   accessor each. The contents sit INSIDE the array's [ ], so
                   skip the opening bracket and scan at bracket depth 0,
                   breaking at the matching ']'. A qw() list lexes to ONE
                   TK::QWORDS token whose text is the raw space-joined words
                   (lexer.cpp), so split it; plain STRING/IDENT names are
                   taken as-is and commas/punctuation ignored. (The old scan
                   started AT the '[' so every content token was at depth >=1
                   and the d==0 name check never matched — the array form never
                   collected a name and fell through as unclassifiable.) */
                int d = 0;
                for (size_t p = k + 2; p < semiIdx; p++) {
                    TK knd = result[p].kind;
                    if (knd == TK::LBRACKET || knd == TK::LPAREN || knd == TK::LBRACE) { d++; continue; }
                    if (knd == TK::RBRACKET || knd == TK::RPAREN || knd == TK::RBRACE) {
                        if (d == 0) break;   /* the array's own closing bracket */
                        d--; continue;
                    }
                    if (d != 0) continue;
                    if (result[p].kind == TK::QWORDS) {
                        const std::string &w = result[p].text;
                        size_t i = 0;
                        while (i < w.size()) {
                            while (i < w.size() && isspace((unsigned char)w[i])) i++;
                            size_t j = i;
                            while (j < w.size() && !isspace((unsigned char)w[j])) j++;
                            if (j > i) names.push_back(w.substr(i, j - i));
                            i = j;
                        }
                    } else if (isNameTok(result[p])) {
                        names.push_back(result[p].text);
                    }
                }
                ok = !names.empty();
            } else if (isNameTok(result[k + 1])) {
                /* single name: has 'name'  or  has name => V */
                names.push_back(result[k + 1].text);
                ok = true;
            }

            if (ok) {
                if (valStart != std::string::npos && valStart < semiIdx) {
                    TK vt = result[valStart].kind;
                    if (vt == TK::INT || vt == TK::FLOAT) {
                        hasDefault = true;
                        defaultExpr = result[valStart].text;
                    } else if (vt == TK::STRING) {
                        /* reconstruct a quoted literal from the stored text
                           (\x01 prefix marks the double-quoted form) */
                        std::string s = result[valStart].text;
                        bool dq = !s.empty() && s[0] == '\x01';
                        if (dq) s = s.substr(1);
                        std::string esc;
                        for (char c : s) {
                            if (c == '\\' || c == '"') esc += '\\';
                            esc += c;
                        }
                        hasDefault = true;
                        defaultExpr = std::string(dq ? "\"" : "'") + esc + (dq ? "\"" : "'");
                    } else if (vt == TK::KW_SUB || vt == TK::BACKSLASH) {
                        /* code-ref default: wrap the following {...} block as
                           `sub __mojo_default__NAME { body }`. The body is the
                           ORIGINAL token stream, not a text re-lex: the old
                           raw-text concatenation dropped STRING tokens' quotes
                           (`open('>>')` re-lexed as `open(>>)` — the shift
                           token — a parse error on Mojo/Log.pm's `has handle`)
                           and glued adjacent IDENTs together (`STDERR unless`
                           became `STDERRunless`). Emitting the tokens as-is
                           preserves strings, `->`, and word boundaries.
                           The default sub is named per attribute name and is
                           emitted in the accessor loop below (makeMojoAccessor
                           references __mojo_default__<its own name>), so a
                           multi-name `has [qw(a b)] => sub {...}` gets one
                           default sub per name instead of all but the first
                           referencing an undefined sub. */
                        size_t bodyStart = valStart + 1;
                        if (bodyStart < semiIdx && result[bodyStart].kind == TK::LBRACE) {
                            int d = 0;
                            size_t bodyEnd = bodyStart;
                            for (size_t p = bodyStart; p < semiIdx; p++) {
                                TK knd = result[p].kind;
                                if (knd == TK::LBRACE || knd == TK::LPAREN || knd == TK::LBRACKET) d++;
                                else if (knd == TK::RBRACE || knd == TK::RPAREN || knd == TK::RBRACKET) { if (--d == 0) { bodyEnd = p; break; } }
                            }
                            codeBodyStart = bodyStart + 1;
                            codeBodyEnd = bodyEnd;
                            isCodeDefault = true;
                            hasDefault = true;
                        }
                    }
                }
                /* emit one accessor per name */
                for (const std::string &nm : names) {
                    if (isCodeDefault) {
                        std::string hdrSrc = "sub __mojo_default__" + nm + " {";
                        std::vector<Token> hdrToks = Lexer(hdrSrc).tokenize();
                        if (!hdrToks.empty() && hdrToks.back().kind == TK::EOF_TOK) hdrToks.pop_back();
                        for (auto &tok : hdrToks) out.push_back(tok);
                        for (size_t p = codeBodyStart; p < codeBodyEnd; p++)
                            out.push_back(result[p]);
                        out.push_back({TK::RBRACE, "}", 0});
                        out.push_back({TK::SEMI, ";", 0});
                    }
                    std::vector<Token> acc = makeMojoAccessor(nm, defaultExpr,
                                                              hasDefault, isCodeDefault);
                    for (auto &tok : acc) out.push_back(tok);
                    out.push_back({TK::SEMI, ";", 0});
                }
                k = semiIdx + 1;
                continue;
            }
            /* unclassifiable: fall through, leave the original `has` token */
        }

        out.push_back(t);
        k++;
    }

    result = std::move(out);
}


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
        "Mojo::Base",
        "Exporter","Carp","POSIX","Scalar::Util",
        "List::Util","Data::Dumper","overload",
        "Math::BigInt","Math::BigInt::GMP","Math::BigFloat",
        "Math::BigRat","bignum","bigint","Math::BigInt::Calc",
        "File::Basename","Getopt::Long","DBI","DBD::SQLite",
        "threads","threads::shared","UNIVERSAL","Time::HiRes",
        "DynaLoader","XSLoader",
        "Cwd","Sys::Hostname","Time::Local","File::Which",
        "File::Spec","File::Spec::Unix","File::Spec::Functions",
        "File::Copy","File::Path","File::Find","File::Glob","File::Temp","Text::Wrap",
        "Storable","JSON::PP","JSON","Cpanel::JSON::XS","Time::Piece","Time::Seconds",
        "Text::CSV","Text::CSV_PP","Text::CSV_XS","Hash::Util","Hash::Util::FieldHash",
        "Try::Tiny","List::MoreUtils","Term::ANSIColor","Encode",
        "Pod::Usage","Sub::Util",
        "FindBin","Symbol","IPC::Open2","IPC::Open3",
        "IO::Handle","IO::File","IO::Socket","IO::Socket::INET","IO::Socket::IP",
        "Socket","MIME::Base64","Digest::MD5","Digest::SHA","Mojo::Util",
        "Getopt::Std","Text::ParseWords","File::Compare","File::stat",
        "English","if","experimental","PerlIO","PerlIO::scalar",
        "HTTP::Tiny","version","autodie",
        "Term::ReadLine","CGI","MIME::QuotedPrint","Digest","Text::Tabs",
        "FileHandle","IO::Seekable","IO::Pipe","IO::Select","IO::Poll","IO::Socket::UNIX","IO::Zlib",
        "SelectSaver","Fatal","open","Test::More",
        /* deprecate: warns only for a module loaded from perl's core
           library that has left the core; a no-op for programs */
        "deprecate",
    };

    std::vector<Token> modTokens;   /* tokens from all inlined modules */
    std::vector<Token> constToks;   /* synthetic constant sub definitions */

    /* #11: `BEGIN { unshift @INC, '/dir' }` / `push (@INC, "/dir")` runs
       before the `use` lines below it, so a literal directory joins the
       module search path (automake, aclocal). D358 ALSO resolves a dir the
       same BEGIN block assigns from an env-or-literal expression
       (`my $pkgdatadir = $ENV{'autom4te_perllibdir'} || '/usr/share/autoconf';
       unshift @INC, $pkgdatadir;` — autoscan/ifnames), reading the env with
       plain getenv() — no runtime primitives, so no runtime-state risk. */
    auto stripDirMarker = [](const std::string &s) {
        return (!s.empty() && s[0] == '\x01') ? s.substr(1) : s;
    };
    /* D358: evaluate a simple @INC-dir expression at tokens[p]:
         'literal'  |  $ENV{'X'} || 'literal'  |  $ENV{'X'} // 'literal'
       On success sets `out` and advances `p` past the expression (onto its
       SEMI). false for anything not statically resolvable. */
    auto tryEvalDirExpr = [&](size_t &p, std::string &out) -> bool {
        if (p >= tokens.size()) return false;
        if (tokens[p].kind == TK::STRING) {
            std::string d = stripDirMarker(tokens[p].text);
            if (d.find('$') != std::string::npos || d.find('@') != std::string::npos) return false;
            out = d; p += 1; return true;
        }
        if (p + 3 < tokens.size() && tokens[p].kind == TK::SCALAR &&
            tokens[p+1].kind == TK::IDENT && tokens[p+1].text == "ENV" &&
            tokens[p+2].kind == TK::LBRACE && tokens[p+3].kind == TK::STRING) {
            std::string envname = stripDirMarker(tokens[p+3].text);
            size_t r = p + 4;
            if (r < tokens.size() && tokens[r].kind == TK::RBRACE) r++;
            if (r + 1 < tokens.size() &&
                (tokens[r].kind == TK::OR2 || tokens[r].kind == TK::DEFINED_OR) &&
                tokens[r+1].kind == TK::STRING) {
                std::string lit = stripDirMarker(tokens[r+1].text);
                const char *ev = getenv(envname.c_str());
                out = (ev && *ev) ? std::string(ev) : lit;
                p = r + 2; return true;
            }
        }
        return false;
    };
    for (size_t i = 0; i + 1 < tokens.size(); i++) {
        if (tokens[i].kind != TK::KW_BEGIN || tokens[i + 1].kind != TK::LBRACE) continue;
        std::map<std::string, std::string> beginVars;   /* D358: this block's dir vars */
        int depth = 0;
        size_t j = i + 1;
        for (; j < tokens.size(); j++) {
            TK k = tokens[j].kind;
            if (k == TK::LBRACE) depth++;
            else if (k == TK::RBRACE) { if (--depth == 0) break; }
            else if (k == TK::KW_MY && j + 3 < tokens.size() &&
                     tokens[j+1].kind == TK::SCALAR && tokens[j+2].kind == TK::IDENT &&
                     tokens[j+3].kind == TK::ASSIGN) {
                /* D358: `my $var = <dir-expr>;` — record a resolvable dir so a
                   later `unshift @INC, $var` in this block can use it. */
                std::string val;
                size_t q = j + 4;
                if (tryEvalDirExpr(q, val)) {
                    beginVars[tokens[j+2].text] = val;
                    j = q - 1;   /* the loop's j++ lands on the SEMI */
                }
            }
            else if ((k == TK::KW_UNSHIFT || k == TK::KW_PUSH) && j + 2 < tokens.size()) {
                bool front = k == TK::KW_UNSHIFT;
                size_t q = j + 1;
                if (tokens[q].kind == TK::LPAREN) q++;
                if (q + 2 >= tokens.size() || tokens[q].kind != TK::ARRAY ||
                    tokens[q + 1].kind != TK::IDENT || tokens[q + 1].text != "INC") continue;
                q += 2;
                std::vector<std::string> dirs;
                while (q + 1 < tokens.size() && tokens[q].kind == TK::COMMA) {
                    std::string d;
                    size_t adv;
                    if (tokens[q+1].kind == TK::STRING) {
                        d = stripDirMarker(tokens[q+1].text);
                        if (d.find('$') != std::string::npos || d.find('@') != std::string::npos) break;
                        adv = 2;
                    } else if (tokens[q+1].kind == TK::SCALAR &&
                               q + 2 < tokens.size() && tokens[q+2].kind == TK::IDENT) {
                        auto it = beginVars.find(tokens[q+2].text);
                        if (it == beginVars.end()) break;   /* unresolvable var */
                        d = it->second;
                        adv = 3;
                    } else break;
                    dirs.push_back(d);
                    q += adv;
                }
                for (size_t di = 0; di < dirs.size(); di++) {
                    const std::string &d = front ? dirs[dirs.size() - 1 - di] : dirs[di];
                    bool have = false;
                    for (auto &e : g_extraLibDirs) if (e == d) { have = true; break; }
                    if (have) continue;
                    if (front) g_extraLibDirs.insert(g_extraLibDirs.begin(), d);
                    else g_extraLibDirs.push_back(d);
                }
            }
        }
        i = j;
    }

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
        /* `use if COND, MODULE => ARGS;` / `no if ...`: evaluate COND now
           (UseIfFolder) and rewrite the statement in place, to `use MODULE
           ARGS;` when it holds or to nothing when it does not, so the
           ordinary `use`/`no` handling (imports, pragmas, `use constant`,
           the parser's `no warnings`) sees a plain statement. perl runs
           COND at BEGIN time, so this is its timing; a condition perlc
           cannot evaluate gets a warning and counts as false. `use unless`
           (no such module in perl) is accepted as the negation. */
        if ((tokens[i].kind == TK::KW_USE ||
             (tokens[i].kind == TK::IDENT && tokens[i].text == "no" &&
              (i == 0 || tokens[i-1].kind == TK::SEMI || tokens[i-1].kind == TK::LBRACE ||
               tokens[i-1].kind == TK::RBRACE))) &&
            i + 1 < tokens.size() &&
            (tokens[i+1].kind == TK::KW_IF || tokens[i+1].kind == TK::KW_UNLESS)) {
            bool negate = tokens[i+1].kind == TK::KW_UNLESS;
            size_t e = i + 2;
            int d = 0;
            size_t sep = std::string::npos;
            while (e < tokens.size() && tokens[e].kind != TK::EOF_TOK) {
                TK k = tokens[e].kind;
                if (k == TK::LBRACE || k == TK::LPAREN || k == TK::LBRACKET) d++;
                else if (k == TK::RBRACE || k == TK::RPAREN || k == TK::RBRACKET) { if (d > 0) d--; }
                else if (d == 0 && k == TK::SEMI) break;
                else if (d == 0 && sep == std::string::npos &&
                         (k == TK::COMMA || k == TK::FATARROW)) sep = e;
                e++;
            }
            /* e: the `;` (or EOF). Without a module there is nothing to load. */
            bool apply = false;
            if (sep != std::string::npos && sep + 1 < e) {
                UseIfFolder f;
                f.T = &tokens; f.p = i + 2; f.end = sep;
                f.pkg = currentPackage;
                for (size_t k = 0; k + 1 < i; k++)
                    if (tokens[k].kind == TK::KW_USE && tokens[k+1].text == "Config") { f.haveConfig = true; break; }
                f.subDefined = [&](const std::string &name) {
                    if (name == "DynaLoader::boot_DynaLoader") return true;
                    if (g_constTokens.count(name)) return true;
                    /* D300: a sub imported earlier (perl ran that import
                       at BEGIN time), or a native module's sub */
                    std::string q = name.find("::") == std::string::npos
                                        ? currentPackage + "::" + name : name;
                    if (g_nativeDefined.count(q)) return true;
                    size_t sc = q.rfind("::");
                    auto bucket = importMap.find(q.substr(0, sc));
                    if (bucket != importMap.end() && bucket->second.count(q.substr(sc + 2)))
                        return true;
                    std::string bare = name.rfind("main::", 0) == 0 ? name.substr(6) : name;
                    for (size_t k = 0; k + 1 < i; k++)
                        if (tokens[k].kind == TK::KW_SUB &&
                            (tokens[k+1].text == bare || tokens[k+1].text == name ||
                             currentPackage + "::" + tokens[k+1].text == name))
                            return true;
                    return false;
                };
                f.moduleAvailable = [&](const std::string &m) {
                    if (PRAGMAS.count(m) || m == "constant" || m == "lib") return true;
                    std::string rel = m;
                    for (size_t k; (k = rel.find("::")) != std::string::npos; ) rel.replace(k, 2, "/");
                    rel += ".pm";
                    struct stat st;
                    /* g_extraLibDirs: -I, PERL5LIB, and `use lib` seen so far */
                    for (auto *dirs : {&g_extraLibDirs, &searchDirsBase})
                        for (auto &dir : *dirs)
                            if (stat((dir + "/" + rel).c_str(), &st) == 0 && S_ISREG(st.st_mode))
                                return true;
                    return false;
                };
                CondVal v = f.evalAll();
                if (f.bad) {
                    fprintf(stderr, "perlc: warning: the condition of `%s %s` at %s line %d uses %s, "
                            "which perlc cannot evaluate at compile time; treating it as false\n",
                            tokens[i].text.c_str(), tokens[i+1].text.c_str(),
                            tokens[i].file ? tokens[i].file : "-", tokens[i].line, f.why.c_str());
                } else {
                    apply = v.truthy() != negate;
                }
            }
            size_t stmtEnd = (e < tokens.size() && tokens[e].kind == TK::SEMI) ? e + 1 : e;
            if (!apply) {
                tokens.erase(tokens.begin() + (std::ptrdiff_t)i, tokens.begin() + (std::ptrdiff_t)stmtEnd);
                continue;
            }
            /* use MODULE ARGS ; — the module token becomes a bareword and the
               comma (or =>) after it goes. */
            Token mod = tokens[sep + 1];
            if (mod.kind == TK::STRING) {
                std::string m = mod.text;
                if (!m.empty() && m[0] == '\x01') m = m.substr(1);
                mod.text = m;
            }
            {   /* the kind a bareword of that name lexes as (warnings, strict, open) */
                std::vector<Token> lt = Lexer(mod.text).tokenize();
                mod.kind = lt.empty() ? TK::IDENT : lt[0].kind;
                if (mod.kind == TK::STRING || mod.kind == TK::EOF_TOK) mod.kind = TK::IDENT;
            }
            size_t argStart = sep + 2;
            if (argStart < e && (tokens[argStart].kind == TK::COMMA || tokens[argStart].kind == TK::FATARROW))
                argStart++;
            /* if.pm calls MODULE->import(ARGS) with ARGS as a list, so an
               empty `()` or `qw()` is no arguments (the default import),
               not `use MODULE ()` */
            bool noArgs = (e - argStart == 2 && tokens[argStart].kind == TK::LPAREN &&
                           tokens[argStart + 1].kind == TK::RPAREN) ||
                          (e - argStart == 1 && tokens[argStart].kind == TK::QWORDS &&
                           tokens[argStart].text.find_first_not_of(" \t\n") == std::string::npos);
            std::vector<Token> repl;
            repl.push_back(tokens[i]);
            repl.push_back(mod);
            if (!noArgs)
                repl.insert(repl.end(), tokens.begin() + (std::ptrdiff_t)argStart, tokens.begin() + (std::ptrdiff_t)e);
            Token semi = e < tokens.size() && tokens[e].kind == TK::SEMI ? tokens[e] : tokens[i];
            semi.kind = TK::SEMI; semi.text = ";";
            repl.push_back(semi);
            tokens.erase(tokens.begin() + (std::ptrdiff_t)i, tokens.begin() + (std::ptrdiff_t)stmtEnd);
            tokens.insert(tokens.begin() + (std::ptrdiff_t)i, repl.begin(), repl.end());
            continue;
        }
        /* ── require "file.pm" or require Module::Name ── */
        if (tokens[i].kind == TK::KW_REQUIRE &&
            i + 1 < tokens.size() &&
            (tokens[i+1].kind == TK::IDENT || tokens[i+1].kind == TK::STRING)) {
            /* D376: a `require` nested inside a sub body (or any block,
               depth > 0) is LAZY in real perl — it runs when the sub
               executes, and is often conditional (`unless (...) { require
               X; }`). D246 eagerly inlined + hoisted such requires to the
               front of the module's top-level code, so a lazily-required
               module's top-level side effects ran at program start — before
               the code that sets up its dependencies, and before real perl
               would ever run them. CPAN's chain hit exactly this:
               FirstTime.pm's `sub init { ... unless ($CPAN::VERSION) {
               require CPAN::Nox; } }` hoisted Nox.pm's
               `$CPAN::META->has_inst(...)` warmup calls to the front of
               CPAN.pm's top-level code — before CPAN.pm:650
               `$META ||= CPAN->new` set $CPAN::META — so Nox.pm:14 died
               on an undef $CPAN::META (real perl never loads Nox there:
               the require is conditional and CPAN.pm is loaded, so
               $CPAN::VERSION is truthy). Fix: leave sub-nested requires as
               runtime requires — the parser compiles `require X;` to
               perl_runtime_require, which do-lib-loads the module on demand
               (matching perl's lazy semantics and perlc's design for
               dynamic requires). File-scope requires (depth 0) run at load
               time like `use`, so they are still eagerly inlined. */
            if (depthAt(i) > 0) {
                size_t rj = i + 2;
                while (rj < tokens.size() && tokens[rj].kind != TK::SEMI &&
                       tokens[rj].kind != TK::EOF_TOK) rj++;
                i = (rj < tokens.size()) ? rj + 1 : rj;
                continue;
            }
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
                /* Snapshot `loaded` BEFORE this require's subtree is marked.
                   If the parse probe below fails, the whole expansion is
                   discarded, so every module this require newly marked must be
                   rolled back too — not just modName. Leaving a subtree member
                   marked `loaded` would make a later `use` of it silently skip
                   inlining (thinking it is already loaded) even though its code
                   was thrown away here: the silent missing-module failure mode
                   (Mojo::UserAgent's IOLoop/Poll/JSON bodies vanishing). The
                   diff `loaded - preLoaded` at failure is exactly this
                   require's subtree additions (minus any a nested probe already
                   rolled back); names present in both predate this require and
                   stay. */
                std::set<std::string> preLoaded = loaded;
                loaded.insert(modName);
                traceModuleLoad("require", modName, fullPath, "inlining");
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
                /* #11: a module reached only by a run-time `require` that perlc
                   cannot parse (CPAN::Meta::YAML's `use B`, under TAP::Harness's
                   `eval { require ... }`) must not fail the whole build: leave
                   it to the run-time require, which fails (inside an eval,
                   catchably) the way a missing module does. */
                {
                    std::vector<Token> probe = expanded;
                    Token eof{TK::EOF_TOK, "", 0};
                    probe.push_back(eof);
                    try {
                        Parser tp(std::move(probe));
                        (void)tp.parseProgram();
                    } catch (const std::exception &e) {
                        /* Roll back the WHOLE subtree this require marked, not
                           just modName: the expansion is discarded, so any later
                           `use` of a subtree member must re-inline it (with its
                           dependencies) rather than silently skip it as already
                           loaded. See the preLoaded snapshot above. */
                        loaded.erase(modName);   /* the runtime require must try it */
                        for (auto it = loaded.begin(); it != loaded.end(); )
                            if (!preLoaded.count(*it)) it = loaded.erase(it);
                            else ++it;
                        return true;             /* found, deliberately not inlined */
                    }
                }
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
        /* #11: a module perlc provides natively counts as loaded (%INC) */
        if (PRAGMAS.count(modName) && !modName.empty() && isupper((unsigned char)modName[0]))
            loaded.insert(modName);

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
            /* D364: clamp — useEnd can be tokens.size() (no EOF sentinel in an
               inlined-module stream); tokens[useEnd] would be OOB. */
            size_t ui = useEnd < tokens.size() ? useEnd : tokens.size() - 1;
            while (ui > 0 && tokens[ui].kind != TK::KW_USE) ui--;
            /* tokens[ui] = 'use', tokens[ui+1] = 'constant', tokens[ui+2..useEnd-1] = definition */
            size_t defStart = ui + 2;
            size_t defEnd   = useEnd; /* exclusive */

            auto emitOneConstSub = [&](const std::string &subName, const std::vector<Token> &valTokens) {
                /* #11: a constant is evaluated once: `use constant handlers
                   => []` is one array every call returns (TAP's handler
                   registry). For an anonymous constructor value the sub
                   caches it: sub NAME { $__PERLC_CONST__::K ||= VALUE } */
                bool anonCtor = !valTokens.empty() &&
                    (valTokens.front().kind == TK::LBRACKET || valTokens.front().kind == TK::LBRACE ||
                     valTokens.front().kind == TK::KW_SUB);
                constToks.push_back({TK::KW_SUB,    "sub",    0});
                constToks.push_back({TK::IDENT,     subName,  0});
                constToks.push_back({TK::LBRACE,    "{",      0});
                if (anonCtor) {
                    std::string key = "__PERLC_CONST__::";
                    for (char c : (subName.find("::") == std::string::npos
                                       ? currentPackage + "::" + subName : subName))
                        key += (c == ':') ? '_' : c;
                    constToks.push_back({TK::SCALAR, "$", 0});
                    constToks.push_back({TK::IDENT,  key, 0});
                    constToks.push_back({TK::OR_ASSIGN, "||=", 0});
                    for (const auto &vt : valTokens) constToks.push_back(vt);
                    constToks.push_back({TK::SEMI,   ";", 0});
                    constToks.push_back({TK::RBRACE, "}", 0});
                    return;
                }
                constToks.push_back({TK::KW_RETURN, "return", 0});
                for (const auto &vt : valTokens) constToks.push_back(vt);
                constToks.push_back({TK::SEMI,      ";",      0});
                constToks.push_back({TK::RBRACE,    "}",      0});
            };
            auto emitConstSub = [&](const std::string &cname, const std::vector<Token> &valTokens) {
                /* a later `use if NAME, ...` evaluates the value's tokens */
                if (isMainScript) g_constTokens[cname] = valTokens;
                else {
                    g_constTokens[currentPackage + "::" + cname] = valTokens;
                    if (visibleUnqualified.count(cname)) g_constTokens[cname] = valTokens;
                }
                /* #11: an anonymous constructor is one value: no inlining
                   (each use would build a new one); calls reach the cache */
                bool anonCtorV = !valTokens.empty() &&
                    (valTokens.front().kind == TK::LBRACKET || valTokens.front().kind == TK::LBRACE ||
                     valTokens.front().kind == TK::KW_SUB);
                if (isMainScript) {
                    /* No cross-package boundary — always create the
                       bareword-global sub (unchanged pre-D26 behavior).
                       #11: inside `package P` it is also P::NAME. */
                    emitOneConstSub(cname, valTokens);
                    if (!currentPackage.empty() && currentPackage != "main" &&
                        cname.find("::") == std::string::npos)
                        emitOneConstSub(currentPackage + "::" + cname, valTokens);
                    if (constMap && !valTokens.empty() && parser && !anonCtorV) {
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
                    if (constMap && !valTokens.empty() && parser && !anonCtorV) {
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

            /* D364: clamp — useEnd can be tokens.size() (no EOF sentinel in an
               inlined-module stream); tokens[mnIdx] would be OOB. */
            size_t mnIdx = useEnd < tokens.size() ? useEnd : tokens.size() - 1;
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
        bool emptyImportList = false;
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
            /* D364: useEnd is the index of the terminating SEMI (or EOF_TOK),
               but the inlined-module token stream (the recursive
               inlineModules call) has NO trailing EOF_TOK sentinel, so an
               unterminated `use` at the very end lets the semicolon scan run
               to j == tokens.size(). useEnd is then used as an EXCLUSIVE bound
               (correct) AND as an INCLUSIVE index by the backward scans below
               (tokens[useEnd] == OOB -> abort). Clamp the scan's start so it
               stays in bounds; the exclusive-bound uses are unaffected. */
            size_t mnIdx = useEnd < tokens.size() ? useEnd : tokens.size() - 1;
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
            /* `use M ()`: import nothing (not even @EXPORT) */
            emptyImportList = afterMod + 1 < useEnd &&
                              tokens[afterMod].kind == TK::LPAREN &&
                              tokens[afterMod + 1].kind == TK::RPAREN;
        }
        if (PRAGMAS.count(modName))
            recordNativeUse(currentPackage, modName, explicitImports, emptyImportList);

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
                            std::vector<std::string> perlTag;
                            if (it == tagmap.end() &&
                                !nativeTagNames(modName, tag, perlTag)) {
                                throw std::runtime_error("\"" + name +
                                    "\" is not defined in %EXPORT_TAGS of the " +
                                    modName + " module");
                            }
                            /* D300: a tag perlc's table lacks takes perl's
                               own list (native_subs.h) */
                            for (auto &n2 : it != tagmap.end() ? it->second : perlTag)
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
            continue;
        }
        if (modName == "IO::Poll") {
            /* IO::Poll (native): the real module is XS-backed (IO.xs — the
               POLL* constants are CODE refs and _poll is XS). perlc provides
               the constants through native_constants.h (codegen's zero-arg
               all-caps dispatch resolves "IO::Poll::<NAME>") and _poll
               natively (perl_io_poll). Map the requested short names to
               their qualified constant calls; a bare `use IO::Poll;` exports
               the real @IO::Poll::EXPORT set. The OO API (new/mask/poll/...)
               is not implemented — Mojo only uses _poll and the constants
               (Mojo::Reactor::Poll, Mojo::Util). */
            std::vector<std::string> names = explicitImports;
            if (names.empty())
                names = {"POLLIN","POLLOUT","POLLERR","POLLHUP","POLLNVAL"};
            for (auto &name : names) {
                if (!name.empty() && name[0] == '\x01') name = name.substr(1);
                if (name.empty() || name[0] == ':') continue;
                importMap[currentPackage][name] = "IO::Poll::" + name;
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
        if (modName == "parent" || modName == "base") {   /* #11: `use base` loads its bases too */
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
                        traceModuleLoad("base", base, fullPath, "inlining");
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

        /* #11: `use Getopt::Long qw(:config no_ignore_case ...)` configures
           at compile time: run Getopt::Long::Configure(...) first. */
        if (modName == "Getopt::Long") {
            std::vector<std::string> cfg;
            bool inCfg = false;
            for (auto imp : explicitImports) {
                if (!imp.empty() && imp[0] == '\x01') imp = imp.substr(1);
                if (imp == ":config") { inCfg = true; continue; }
                if (inCfg) cfg.push_back(imp);
            }
            if (!cfg.empty()) {
                modTokens.push_back({TK::IDENT, "Getopt::Long::Configure", 0});
                modTokens.push_back({TK::LPAREN, "(", 0});
                for (size_t ci = 0; ci < cfg.size(); ci++) {
                    if (ci) modTokens.push_back({TK::COMMA, ",", 0});
                    modTokens.push_back({TK::STRING, cfg[ci], 0});
                }
                modTokens.push_back({TK::RPAREN, ")", 0});
                modTokens.push_back({TK::SEMI, ";", 0});
            }
        }

        /* Mojo::Base — a native minimal base class. perlc must NOT inline the
           real Mojo/Base.pm: its `state %weak_names`, `use mro`,
           `use constant ROLES => eval {...}`, and Role::Tiny/Future meta all
           run at runtime. Instead recognise `use Mojo::Base ARGS` here: push the
           base class onto the caller's @ISA via a synthetic `our @ISA = (...)`
           (emitted to modTokens, so it runs at runtime before the caller's
           body — the same mechanism the `base`/`parent` handler above uses,
           because `tokens` here is logically const and cannot be spliced at
           the use site) so `SubClass->new` dispatches to the native
           Mojo::Base::new through perl_isa_dfs_match; and mark the caller as
           owning Mojo::Base's `has` so the tail-of-inlineModules rewrite turns
           `has 'x';` into a compiled accessor. Real perl's -strict/-warnings/
           -utf8/-feature are perlc defaults; -role/-async_await/-signatures are
           out of scope and treated as no-ops. */
        if (modName == "Mojo::Base") {
            bool installsHas = false;
            std::string baseClass;
            for (auto &raw : explicitImports) {
                std::string f = raw;
                if (!f.empty() && f[0] == '\x01') f = f.substr(1);
                if (f == "-base" || f == "base") {
                    installsHas = true;
                } else if (!f.empty() && f[0] != '-' && f[0] != ':') {
                    /* a bare base-class name: use Mojo::Base 'SomeClass' */
                    baseClass = f;
                    installsHas = true;
                }
            }
            if (installsHas) {
                std::string base = baseClass.empty() ? std::string("Mojo::Base") : baseClass;
                g_mojoBasePkgs.insert(currentPackage);
                /* emit: package <caller>; our @ISA = ('base');  (runs at runtime) */
                modTokens.push_back({TK::KW_PACKAGE, "package", 0});
                modTokens.push_back({TK::IDENT, currentPackage, 0});
                modTokens.push_back({TK::SEMI, ";", 0});
                modTokens.push_back({TK::KW_OUR, "our", 0});
                modTokens.push_back({TK::ARRAY, "@", 0});
                modTokens.push_back({TK::IDENT, "ISA", 0});
                modTokens.push_back({TK::ASSIGN, "=", 0});
                modTokens.push_back({TK::LPAREN, "(", 0});
                modTokens.push_back({TK::STRING, base, 0});
                modTokens.push_back({TK::RPAREN, ")", 0});
                modTokens.push_back({TK::SEMI, ";", 0});
            }
            /* The real Mojo::Base (Base.pm's import, module branch) does
               `require(class_to_path($flag)) unless $flag->can('new')` —
               the base class's .pm and its whole dependency tree load
               before the caller's body runs. perlc used to only push the
               name onto @ISA, so `use Mojo::Base 'Mojolicious'` left
               Mojolicious.pm unloaded and Mojolicious::Lite->new (Lite's
               import bootstrap) died "Can't locate object method new".
               Inline the base class here exactly like a normal `use`
               does — minus the import() call, since a `require` never
               runs import(). */
            if (!baseClass.empty() && baseClass != "Mojo::Base" &&
                !loaded.count(baseClass)) {
                std::string basePath = baseClass;
                for (char &c : basePath) if (c == ':') c = '/';
                while (basePath.find("//") != std::string::npos)
                    basePath.replace(basePath.find("//"), 2, "/");
                basePath += ".pm";
                std::vector<std::string> baseDirs = {
                    baseDir, baseDir + "/lib", "lib", "lib/lib/perl5", "."
                };
                baseDirs.insert(baseDirs.begin(),
                                g_extraLibDirs.begin(), g_extraLibDirs.end());
                appendHostIncDirs(baseDirs);
                bool baseFound = false;
                for (auto &dir : baseDirs) {
                    std::string fullPath = dir + "/" + basePath;
                    if (access(fullPath.c_str(), R_OK) != 0) continue;
                    baseFound = true;
                    loaded.insert(baseClass);
                    traceModuleLoad("use", baseClass, fullPath,
                                    "inlining (Mojo::Base base class)");
                    Lexer baseLexer(readFile(fullPath), fullPath);
                    auto baseToks = baseLexer.tokenize();
                    if (!baseToks.empty() && baseToks.back().kind == TK::EOF_TOK)
                        baseToks.pop_back();
                    auto baseExpanded = inlineModules(baseToks, dirOf(fullPath),
                                                      loaded, importMap, constMap,
                                                      parser, /*isMainScript=*/false,
                                                      /*explicitImportNames=*/{});
                    placeExpanded(std::move(baseExpanded));
                    break;
                }
                if (!baseFound && baseClass.find("::") != std::string::npos) {
                    traceModuleLoad("use", baseClass, "", "not found");
                    std::string incList;
                    for (auto &d : baseDirs)
                        incList += (incList.empty() ? "" : " ") + d;
                    throw std::runtime_error("Can't locate " + basePath +
                                             " in @INC (searched: " + incList + ")");
                }
            }
            continue;
        }

        /* D340: `use Mojo::DynamicMethods -dispatch` opts a package into
           per-object dynamic dispatch: its real import() unshifts
           "<pkg>::_Dynamic" onto "<pkg>::ISA". perlc's import()-emission
           (below) is gated to the main script, so an INLINED module's opt-in
           never ran and "_Dynamic" never entered the ISA — dispatch could not
           reach the helpers Mojo::DynamicMethods registers there, and the app
           died `Can't locate object method "exception_format" via package
           "Mojolicious::Controller"`. Add "_Dynamic" to the caller's @ISA
           here, reusing the modTokens `our @ISA` mechanism `use parent` /
           Mojo::Base use (perl_set_isa appends, so the base set by
           `use Mojo::Base` is kept). The module body is still inlined below,
           so Mojo::DynamicMethods::register (which monkey-patches each helper
           onto _Dynamic at runtime) is present. The real import's `can`
           override is not replicated (it only hides dynamic methods from
           `can`). */
        if (modName == "Mojo::DynamicMethods") {
            bool dmDispatch = false;
            for (auto &raw : explicitImports) {
                std::string f = raw;
                if (!f.empty() && f[0] == '\x01') f = f.substr(1);
                /* extractQw skips the MINUS token, so `-dispatch`
                   arrives as plain "dispatch"; accept both spellings. */
                if (f == "-dispatch" || f == "dispatch") dmDispatch = true;
            }
            if (dmDispatch && !currentPackage.empty() && currentPackage != "main") {
                std::string dynPkg = currentPackage + "::_Dynamic";
                modTokens.push_back({TK::KW_PACKAGE, "package", 0});
                modTokens.push_back({TK::IDENT, currentPackage, 0});
                modTokens.push_back({TK::SEMI, ";", 0});
                modTokens.push_back({TK::KW_OUR, "our", 0});
                modTokens.push_back({TK::ARRAY, "@", 0});
                modTokens.push_back({TK::IDENT, "ISA", 0});
                modTokens.push_back({TK::ASSIGN, "=", 0});
                modTokens.push_back({TK::LPAREN, "(", 0});
                modTokens.push_back({TK::STRING, dynPkg, 0});
                modTokens.push_back({TK::RPAREN, ")", 0});
                modTokens.push_back({TK::SEMI, ";", 0});
            }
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
            /* a later package's plain `use M;` imports @EXPORT there too */
            if (explicitImports.empty() && !emptyImportList) {
                for (auto &dir : searchDirs) {
                    std::string fullPath = dir + "/" + modPath;
                    if (access(fullPath.c_str(), R_OK) != 0) continue;
                    auto exports =
                        scanExports(Lexer(readFile(fullPath), fullPath).tokenize());
                    auto it = exports.find("EXPORT");
                    if (it != exports.end())
                        for (auto &name : it->second)
                            importMap[currentPackage][name] = modName + "::" + name;
                    break;
                }
            }
            if (!explicitImports.empty()) {
                for (auto &dir : searchDirs) {
                    std::string fullPath = dir + "/" + modPath;
                    if (access(fullPath.c_str(), R_OK) != 0) continue;
                    /* D128: transient tokens for export scanning only —
                       never reach the parser, so the file tag is harmless
                       either way. */
                    /* custom import(): the module owns its namespace,
                       so accept the request without validating it
                       against @EXPORT (see hasCustomImport). */
                    auto modToks2 =
                        Lexer(readFile(fullPath), fullPath).tokenize();
                    auto exports = scanExports(modToks2);
                    bool customImport =
                        g_hasCustomImport.insert(modName).second
                            ? hasCustomImport(modToks2)
                            : (g_hasCustomImport.count(modName) != 0);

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
                        if (!customImport && !exportedElsewhere(name) && !constMap->count(name)) {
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
            traceModuleLoad("use", modName, fullPath, "inlining");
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
            /* custom import(): the module owns its namespace, so
               accept requested names without @EXPORT validation. */
            bool customImport =
                g_hasCustomImport.insert(modName).second
                    ? hasCustomImport(modToks)
                    : (g_hasCustomImport.count(modName) != 0);

            /* Import-chain execution: real Perl runs `Module->import(ARGS)`
               when it compiles `use Module ARGS;`. perlc inlines the module
               body but used to skip the import() call, so a module whose
               bootstrap lives in import() (Mojolicious::Lite's route-verb
               monkey_patch, a custom DSL import) never ran and the runtime
               subs it installs never existed. Emit the call here, in the
               package that wrote the `use`, appended to modTokens right
               after the module body so it runs at the top of the program
               (perlc's compile-time-import model) with `caller` resolving to
               that package. Gated to modules with their own `sub import`:
               Exporter-based modules keep the existing compile-time
               importMap behavior, and native/pragma modules never reach this
               branch. */
            if (customImport && isMainScript) {
                /* Carry the `use` statement's own line onto every synthetic
                   token. Two things depend on it: (1) real perl's caller()
                   inside import() reports the line of the `use` that pulled
                   the module in, and the emitted method call's frame records
                   the node line; (2) the parser's per-source-file warnings
                   marker (parseProgram) only inserts the "back to the main
                   script" marker for a token with line > 0 — without a real
                   line these synthetic tokens (file == nullptr) leave
                   warnFile_ pointing at the inlined module, so curFile() and
                   caller()[1] resolve to the module's .pm instead of the
                   script that wrote the `use`. Walk back from the statement's
                   SEMI to its `use` keyword for the line. */
                int useLine = 0;
                {
                    /* D364: clamp — useEnd can be tokens.size() (no EOF
                       sentinel in an inlined-module stream); tokens[ui] OOB. */
                    size_t ui = useEnd < tokens.size() ? useEnd : tokens.size() - 1;
                    while (ui > 0 && tokens[ui].kind != TK::KW_USE) ui--;
                    if (ui < tokens.size() && tokens[ui].kind == TK::KW_USE)
                        useLine = tokens[ui].line;
                }
                if (useLine <= 0) useLine = 1;
                modTokens.push_back({TK::KW_PACKAGE, "package", useLine});
                modTokens.push_back({TK::IDENT,
                    currentPackage.empty() ? std::string("main") : currentPackage, useLine});
                modTokens.push_back({TK::SEMI, ";", useLine});
                modTokens.push_back({TK::IDENT, modName, useLine});
                modTokens.push_back({TK::ARROW, "->", useLine});
                modTokens.push_back({TK::IDENT, "import", useLine});
                modTokens.push_back({TK::LPAREN, "(", useLine});
                for (size_t ai = 0; ai < explicitImports.size(); ai++) {
                    std::string a = explicitImports[ai];
                    if (!a.empty() && a[0] == '\x01') a = a.substr(1);
                    if (a.size() >= 2 &&
                        ((a.front() == '\'' && a.back() == '\'') ||
                         (a.front() == '"'  && a.back() == '"')))
                        a = a.substr(1, a.size() - 2);
                    if (ai) modTokens.push_back({TK::COMMA, ",", useLine});
                    modTokens.push_back({TK::STRING, a, useLine});
                }
                modTokens.push_back({TK::RPAREN, ")", useLine});
                modTokens.push_back({TK::SEMI, ";", useLine});
            }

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
                    if (!customImport && !exportedElsewhere(name) && !constMap->count(name)) {
                        throw std::runtime_error("\"" + name + "\" is not exported by the " +
                                                  modName + " module");
                    }
                }
                importList = effectiveImports;
            } else if (!emptyImportList) {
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
            traceModuleLoad("use", modName, "", "not found");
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

    /* Mojo::Base: expand every `has`/`attr` statement in a Mojo::Base
       package into its compiled accessor sub(s) (see rewriteMojoHas). All
       packages that consumed `use Mojo::Base` are recorded in the global
       g_mojoBasePkgs by the use-handler above, so one pass over the fully
       assembled stream — main-script `has` tokens (now in `tokens`) and any
       inlined module bodies (in `modTokens`) — covers them all. */
    rewriteMojoHas(result);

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
              << "  --debug     Trace module loads to stderr (which .pm files are inlined)\n"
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
        else if (!strcmp(argv[i], "--debug"))   g_traceModules = true;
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
            /* D337: real Mojo::Util defines steady_time with an EMPTY
               prototype (`monkey_patch(__PACKAGE__, 'steady_time', MONOTONIC
               ? sub () { clock_gettime(...) } : ...)`), so `steady_time + $x`
               is steady_time() + $x — the right operand is NOT absorbed as an
               argument the way a no-prototype sub's would be (`f + 5`
               evaluates as f(5)). perlc's native steady_time carries no
               prototype, so the bareword fell to the bare-call absorption
               (PLUS is a bareCallArgStart) and Mojo::Reactor::Poll::again's
               `$timer->{time} = steady_time + $timer->{after}` silently
               became steady_time($after) — the stream timeout fired
               instantly and closed every connection. Seed the empty
               prototype (only when Mojo::Util is actually in use) so the
               parser's empty-proto path builds a zero-arg call. */
            if (g_nativeTarget.count("Mojo::Util::steady_time")) {
                protoMap["steady_time"] = protoMap["Mojo::Util::steady_time"] = "";
            }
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
        parser.setNativeDefined(&g_nativeDefined);
        parser.setNativeTarget(&g_nativeTarget);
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
        cg.setImportAliases(parser.importAliases());
        cg.setNativeDefined(g_nativeDefined);
        cg.setNativeTarget(g_nativeTarget);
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
               second copy of every runtime global.

               D374: -Bsymbolic binds THIS .so's internal references to its
               OWN definitions. Without it, a perlsub_* fn-ptr slot for a
               sub the host binary ALSO defines (the same module statically
               inlined into the host — e.g. Encode::Alias via
               ExtUtils::MakeMaker::Locale) carries an R_X86_64_GLOB_DAT
               that the dynamic linker resolves through the global scope,
               where the executable's symbol WINS — so the .so silently ran
               the host's copy against the host's (possibly not-yet-
               initialized — module global init runs at its `use` position)
               unit globals: cpan's runtime `do LWP/UserAgent.pm` (which
               inlines Encode::Locale -> Encode::Alias) crashed in the
               host's define_alias on a NULL %Alias (segfault at NULL+0x220,
               the ->tie field). Undefined perl_* runtime imports are
               unaffected (they stay host-resolved by design); dlsym of
               __perlc_do_run and the method registry (fn pointers passed
               to perl_register_method) are unaffected too. The flag must be
               -Wl,-Bsymbolic: the clang driver does NOT forward a bare
               -Bsymbolic to the linker (verified: interposition still
               happens with a bare flag). */
            std::string cmd = "clang-22 -O" + std::to_string(optLevel) +
                               " -march=native -Wno-atomic-alignment -shared -fPIC -Wl,-Bsymbolic";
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
         cmd += " -o " + outputFile + " -lm -lpcre2-8 -lsqlite3 -latomic -ldl -lcrypto -lz 2>&1";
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
