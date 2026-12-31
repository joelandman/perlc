#pragma once
#include "lexer.h"
#include "ast.h"
#include <vector>
#include <map>
#include <set>
#include <string>

class Parser {
public:
    explicit Parser(std::vector<Token> tokens);
    /* importMap: short_name → qualified Module::name for re-exported
       symbols. It is PACKAGE-SCOPED: keyed by the caller's package so a
       module's import() only makes its names available unqualified in the
       package that imported them (real Perl semantics) instead of leaking
       into every package. The empty-string "" bucket holds builtin
       overrides (Time::HiRes::time, ...) that apply in all packages.
       resolveImport() checks the current package first, then "" for the
       builtin fallback. */
    const std::string *resolveImport(const std::string &name) const {
        /* D300: `Pkg::name` for a name imported into Pkg is the same sub
           (Exporter aliases the glob), from any package. */
        size_t sep = name.rfind("::");
        if (sep != std::string::npos && sep > 0) {
            auto qp = importMap_.find(name.substr(0, sep));
            if (qp == importMap_.end()) return nullptr;
            auto it = qp->second.find(name.substr(sep + 2));
            return it != qp->second.end() ? &it->second : nullptr;
        }
        auto byPkg = importMap_.find(currentPackage_);
        if (byPkg != importMap_.end()) {
            auto it = byPkg->second.find(name);
            if (it != byPkg->second.end()) return &it->second;
        }
        auto glob = importMap_.find("");
        if (glob != importMap_.end()) {
            auto it = glob->second.find(name);
            if (it != glob->second.end()) return &it->second;
        }
        return nullptr;
    }
    /* unimport(): `no MODULE qw(names)` calls `MODULE->unimport(names)` at
       compile time, removing those names from the caller's namespace for the
       rest of the enclosing block. perlc models import() as a package-scoped
       compile-time map (importMap_), so unimport() simply ERASES each name
       from the current package's bucket. Because the parser walks statements
       in source order and resolveImport() is consulted eagerly while building
       each node, erasing here takes effect for every name parsed AFTER the
       `no` (matching Perl's lexical scoping) while earlier calls keep
       resolving unqualified. Bare `no MODULE` (no list) erases nothing,
       matching Perl's default-Exporter unimport. */
    void unimportName(const std::string &name) {
        auto byPkg = importMap_.find(currentPackage_);
        if (byPkg == importMap_.end()) return;
        auto it = byPkg->second.find(name);
        if (it != byPkg->second.end()) byPkg->second.erase(it);
    }
    /* D300: every package's imported names, as (Pkg::name, target). */
    std::vector<std::pair<std::string,std::string>> importAliases() const {
        std::vector<std::pair<std::string,std::string>> out;
        for (auto &pkg : importMap_) {
            if (pkg.first.empty()) continue;   /* builtin overrides */
            for (auto &kv : pkg.second)
                out.emplace_back(pkg.first + "::" + kv.first, kv.second);
        }
        return out;
    }
    /* D300: "M::f" / "Pkg::f" names of native module subs (main.cpp) */
    void setNativeDefined(const std::set<std::string> *s) { nativeDefined_ = s; }
    /* D301: g_nativeDefined name -> module function (main.cpp) */
    void setNativeTarget(const std::map<std::string, std::string> *m) { nativeTarget_ = m; }
    void setImportMap(std::map<std::string, std::map<std::string,std::string>> m) { importMap_ = std::move(m); }
    void setConstMap(std::map<std::string, NodePtr> m)      { constMap_  = std::move(m); }
    /* Native modules with `&` prototypes (Try::Tiny, List::MoreUtils)
       seed protoMap_ so `try { } catch { }` / `firstidx { } @list`
       parse as block-form calls. */
    void setProtoMap(std::map<std::string, std::string> m) {
        for (auto &kv : m) protoMap_[kv.first] = kv.second;
    }
    /* W19: non-owning view for parseExprFromTokens' throwaway parser —
       constMap_ entries are cloned at each use (parsePrimary), so sharing
       the map without transferring ownership is safe for the parse's
       lifetime. */
    void setConstMapView(const std::map<std::string, NodePtr> *m) {
        for (const auto &kv : *m) constMap_[kv.first] = kv.second->clone();
    }
    static NodePtr parseExprFromTokens(std::vector<Token> tokens);  /* pre-parse const value expr */
    /* W19: same, but seed the throwaway parser with the constants already
       declared by earlier `use constant` statements — `use constant B => A + 1`
       parses its value in a fresh parser, and without the map `A` falls to
       the bareword-call heuristic (PLUS is a valid arg starter), producing
       Call(A,[1]) instead of the constant's value. main.cpp must pass its
       constMap for the chain to resolve (parser-side support only). */
    static NodePtr parseExprFromTokens(std::vector<Token> tokens,
                                       const std::map<std::string, NodePtr> *consts);
    /* D109: entry point for codegen to interpolate a raw string (e.g. an
       s///REPLACEMENT/ that isn't a plain literal) outside of a normal
       parse pass, using the same variable-interpolation scanner ordinary
       "..." literals go through. `pkg` seeds currentPackage_ so a bare
       `$Pkg::var` in the text resolves against the caller's actual
       compiling package instead of always "main". */
    static NodePtr parseInterpString(const std::string &raw, int line,
                                      const std::string &pkg = "main");
    static NodeList parseExprListFromTokens(std::vector<Token> tokens);  /* comma-separated list, e.g. slice indices/keys */
    NodePtr parseProgram();   /* returns a Block */
    void setPackage(const std::string &pkg) { currentPackage_ = pkg; }   /* #11: eval STRING's package */
    /* D56: warnings state accessors for codegen */
    bool getWarningsEnabled() const      { return warningsEnabled_; }
    bool getWarningsUninitialized() const { return warningsUninitialized_; }
    bool getEnglishEnabled() const       { return englishEnabled_; }
    bool getThreadsShared() const        { return threadsShared_; }
    bool getAutodieEnabled() const       { return autodieEnabled_; }
    bool getOpenStdUtf8() const          { return openStdUtf8_; }
    /* D128: tell the parser which registered source-file tag (Token::file)
       belongs to the main script. A parse error whose current token carries
       a different (or any, when this is unset) non-null tag is reported as
       "Parse error in <file> line N:" — the module's own file and internal
       line — instead of the legacy main-script-only format. */
    void setMainFileTag(const char *t)   { mainFileTag_ = t; }

private:
    std::vector<Token>              toks_;
    size_t                          pos_ = 0;
    std::string                     currentPackage_ = "main";
    int                             subDepth_        = 0;
    int                             anonCount_       = 0; /* D10: per-parse anon sub ids */
    std::map<std::string,std::map<std::string,std::string>> importMap_;  /* pkg → (short → qualified call names) */
    const std::set<std::string> *nativeDefined_ = nullptr;  /* D300: see main.cpp g_nativeDefined */
    const std::map<std::string, std::string> *nativeTarget_ = nullptr;  /* D301 */
    std::set<std::string> nativeWraps_;   /* D301: module functions taken as code values */
    std::set<std::string> canNames_;      /* D301: literal `->can('NAME')` names */
    std::set<std::string> beginGlobSubs_; /* #11: "Pkg::NAME" from BEGIN { *NAME = sub ... } */
    std::set<std::string> beginGlobConsts_; /* #11: the `sub () {...}` ones (take no args) */
    std::set<std::string> declaredSubs_;  /* #11: "Pkg::NAME" of every `sub NAME` (and constant) */
    void noteNativeRef(const std::string &name);
    void appendNativeWrappers(NodeList &stmts);
    std::map<std::string,NodePtr>     constMap_;   /* constant name → parsed AST */
    std::map<std::string,std::string> protoMap_;   /* sub name → prototype string */
    bool noSemi_ = false;        /* D299f: the last statement ended without `;` mid-block */
    bool inKeyContext_ = false;  /* true when parsing hash keys — barewords are strings */

    /* D56: warnings pragma state */
    bool warningsEnabled_     = false;
    bool warningsUninitialized_ = false;
    bool signaturesEnabled_   = false; /* use v5.20+ / use feature 'signatures' */
    bool utf8Enabled_         = false; /* use utf8 — string lits are characters */
    bool englishEnabled_      = false; /* use English — $PID, $OS_ERROR, … */
    bool threadsShared_       = false; /* use threads::shared (D299) */
    bool autodieEnabled_      = false; /* use autodie — builtins croak on fail */
    bool openStdUtf8_         = false; /* use open qw(:std :utf8) */
    bool                     strWide_ = false; /* D154: literal being built came from a wide "\x{...}" token */
    std::set<std::string>    knownBareFH_; /* open LOG, ... → print LOG */
    /* D128: registered Token::file tag of the main script (nullptr when
       unset — every non-null tag then reports as a foreign file). */
    const char *mainFileTag_ = nullptr;
    /* D128: the one place that decides how a parse error is prefixed.
       Token is tagged with its source file (Token::file); an erroring
       token from an inlined module reports the module's own file name and
       internal line ("Parse error in X.pm line N: msg"); a main-script or
       untagged token keeps the exact legacy "Parse error line N: msg". */
    std::string parseErrPrefix(int line) const;
    NodePtr litStr(std::string s, int line); /* StringLit; UTF-8 flag if use utf8 */

    Token &cur();
    Token &peek(int offset = 1);
    bool   check(TK k) const;
    bool   checkIdent(const std::string &s) const;
    Token  consume(TK k, const char *msg = nullptr);
    Token  advance();
    bool   match(TK k);

    NodePtr parseStmt();
    NodePtr parseStmtInner();
    NodePtr parseTie(int line); /* tie VAR, CLASS, LIST — statement or expression */
    NodePtr parseBlock();
    bool scanBraceHashLike();
    /* D125: the whole `use MODULE`/`use pragma`/`no PRAGMA` statement
       handling, previously reachable only from parseProgram()'s file-level
       loop — so `use strict;` / `no warnings 'numeric';` inside any
       nested block or sub body was a hard parse error. Extracted verbatim
       (the caller has already consumed nothing) so both parseProgram() and
       parseStmt() share one implementation. Advances past the statement
       and returns the statement node(s) to splice into the caller's
       statement list (multiple for `use parent`), or an empty Block for
       fully-ignored pragmas. */
    NodePtr parseUseNoStmt();
    NodePtr parseIf();
    NodePtr parseWhile();
    NodePtr parseFor();
    NodePtr parseForeach();
    NodePtr parseForOrForeachCommon(int line);
    NodePtr parseForeachBody(int line);
    NodePtr parseSub();
    NodePtr parseMy();
    /* D191: `our $a = our $b = EXPR` / `my $a = my $b = EXPR` — a
       declaration used as an assignment term. Statement-level parseMy
       stays the entry for a leading my/our (it consumes `;` and low-prec
       `or`). Returns nullptr when the next tokens are not my/our + sigil. */
    NodePtr parseDeclExpr();
    NodePtr parsePrint(bool isSay);
    /* D225: printf after the keyword has been consumed. Does not take
       the trailing semicolon — callers (statement, `return`, `and`) do. */
    NodePtr parsePrintfBody(int line);
    NodePtr parsePush();
    NodePtr parseUnshift();
    /* D234: require Module / "file" / VERSION / EXPR. Does not consume `;`. */
    NodePtr parseRequire(int line);
    NodePtr parseReturn();
    NodePtr parseFormat();
    NodePtr parseWrite();

    bool    isModifier() const;
    NodePtr parseModifier(NodePtr stmt, int line);
    NodePtr parseNamedUnaryArg(bool parens, int line); /* D155: named-unary operand ($_ default, binds tighter than cmp) */
    NodePtr parseFhArg(bool parens);              /* D152: filehandle arg: bareword → Typeglob */
    NodePtr parseListOpArg(bool parens);          /* D150: list-op argument: parseExpr in parens, else stops at and/or/xor */
    NodePtr stmtValueExpr(Node &stmt, int line); /* D150: value of STMT as an or/and LHS; nullptr if STMT never completes */
    bool atLowOrOp();                              /* next token is low-precedence or/and/xor */
    bool atTrailingDelim();                        /* D191: cur() is }/)/] — cannot start a list element (a preceding comma was trailing) */
    bool consumeTrailingComma();                   /* D191: if cur() is a comma whose next token terminates the scope/statement, consume it */
    NodePtr finishDeclLowOr(NodePtr decl, NodePtr var, int line); /* D150: (my $x = INIT) or RHS */
    NodePtr consumeLowOrChain(NodePtr init);  /* consume or/and/xor statement separators, folding onto init; returns the chain (or init) */

    NodePtr parseExpr();
    NodePtr parseCondExpr();  /* D369: control-flow condition; a comma expr becomes an ArrayLit (scalar ctx = last element, all evaluated) */
    NodePtr parseLowOr();
    NodePtr parseLowAnd();
    NodePtr parseLowNot();
    NodePtr parseOrRhs();  /* rhs of low-precedence or/and — may be a stmt */
    NodePtr parseDieWarnBody(bool isDie, int line);  /* die/warn body without leading KW or trailing `;` */
    NodePtr parseLastNextRedoBody(NK kind, int line);  /* last/next/redo body without leading KW or trailing `;` */
    NodePtr parseGotoBody(int line);  /* D370: goto target body (KW_GOTO already consumed); no trailing `;`/modifier */
    NodePtr parseAssign();
    NodePtr parseTernary();
    NodePtr parseRange();
    NodePtr parseOr();
    NodePtr parseAnd();
    NodePtr parseBitOr();
    NodePtr parseBitAnd();
    NodePtr parseNot();
    NodePtr parseCmp();
    NodePtr parseBinding();
    NodePtr parseShift();
    NodePtr parseAdd();
    NodePtr parseMul();
    NodePtr parseUnary();
    NodePtr parsePow();
    NodePtr parsePostfix();
    NodePtr parsePrimary();
    NodePtr parseCall(std::string name, int line);
    bool    looksLikeBareCallArg() const; /* D36 */
    /* W23: inside a hash-key context, is the current keyword token a
       builtin followed by an argument starter (so it is a real call,
       not a string key)?  cur() must be a KW_* token. */
    bool    inKeyBuiltinFollowedByArg() const;
    NodePtr parseBareCall(std::string name, int line); /* D36: foo "arg" without () */
    std::string parsePrototype();
    bool        looksLikeSignature() const;
    NodePtr     parseSignaturePrefix(int line); /* my ($x,$y)=@_; defaults */
    void        rememberProto(const std::string &name, const std::string &proto);
    const std::string *lookupProto(const std::string &name) const;
    void        checkProtoArity(const std::string &name, const std::string &proto,
                                int nargs, int line);
    NodePtr     parseAmpBlockCall(std::string name, const std::string &proto, int line);
    NodePtr     parseAmpSubTest(int line, bool hasParen, bool isExists);
    NodePtr     parseAnonSubBody(int line, const std::string &proto,
                                 NodePtr sigPrefix = nullptr);
    /* regexMode: scanning a REGEX pattern (interpRegexPattern) rather than a
       double-quoted string. In a regex `$` is the end-of-string anchor, so
       `$` + punctuation (`$)` `$(` `$!` ...) and the format special vars are
       literal text, never interpolations (D315). Strings keep Perl's real
       special-variable behavior. */
    NodePtr parseStringInterp(const std::string &raw, int line, bool regexMode = false);
    NodePtr parseSubscript(NodePtr base, int line); /* chains ->[]/->{}  */
    NodePtr parseHashKeySingle(); /* $h{"a","b"} multi-dim-emulation key */
    /* D120: subscript group(s) inside interpolated strings — see
       parseStringInterp for the node shapes. */
    NodePtr interpRegexPattern(const std::string &pattern, int line,
                               const std::string &flags = "");
    NodePtr parseSubscriptGroup(const std::string &raw, size_t &i, int line,
                                const char *nameRef, bool isOpenBracket,
                                NodePtr exprRef = nullptr);

    NodeList parseArgList();
};
