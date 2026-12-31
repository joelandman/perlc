#include "parser.h"
#include "lexer.h"
#include <iterator>
#include <stdexcept>
#include <sstream>
#include <cstdlib>
#include <cctype>
#include <cerrno>

/* Defined next to Parser::looksLikeBareCallArg (which now delegates to
   it); forward-declared here because the hash-key-context branch in
   parsePrimary asks about the token AFTER a not-yet-advanced name. */
static bool bareCallArgStarts(TK k);

/* Named low-precedence/word operators that, following a `$fh IDENT`
   sequence in print/say/printf's filehandle-detection heuristic, indicate
   the IDENT is actually an operator (e.g. `print $x eq $y`) rather than a
   filehandle name (e.g. `print $fh @args`). */
/* D171 (found while verifying the compound-assign lvalue crash fix):
   a quoted hash key inside string interpolation ("$h{'key'}",
   "$h{\"key\"}") was being used as the literal, quote-included text
   (`'key'`, 3 extra chars) instead of the quoted string's VALUE —
   `"$opts{'x'}"` silently printed nothing because the lookup key was
   the 3-character string "'x'", not "x". Real Perl's interpolation
   scanner strips exactly one matching layer of '...'/"..." around an
   interpolated subscript's key text before using it as a bareword
   string. Minimal: does not interpret backslash escapes inside a
   double-quoted key — a key containing e.g. \" would need a nested
   string lexer this intentionally avoids. */
static std::string stripInterpKeyQuotes(const std::string &s) {
    if (s.size() >= 2 &&
        ((s.front() == '\'' && s.back() == '\'') ||
         (s.front() == '"'  && s.back() == '"')))
        return s.substr(1, s.size() - 2);
    return s;
}

static bool isCmpOpWord(const std::string &w) {
    static const std::string cmpOps[] = {"eq","ne","lt","gt","le","ge","cmp","x","xor","and","or","not",""};
    for (int i = 0; !cmpOps[i].empty(); i++)
        if (w == cmpOps[i]) return true;
    return false;
}

/* Any compound-assignment operator token (+=, -=, .=, ||=, //=, &, ...).
   Used so a freshly-declared `my $x <cmp> EXPR` (e.g. ptar's
   `my $usage .= <<'=cut';`) parses — the RHS initializes the fresh scalar
   the same way `my $x = EXPR` would, which is all the compile-only corpus
   needs. */
static bool isCompoundAssignOp(TK k) {
    switch (k) {
    case TK::PLUS_ASSIGN: case TK::MINUS_ASSIGN: case TK::STAR_ASSIGN:
    case TK::SLASH_ASSIGN: case TK::DOT_ASSIGN: case TK::PERCENT_ASSIGN:
    case TK::POW_ASSIGN: case TK::OR_ASSIGN: case TK::AND_ASSIGN:
    case TK::DEFINED_OR_ASSIGN: case TK::X_ASSIGN:
    case TK::BITAND_ASSIGN: case TK::BITOR_ASSIGN: case TK::BITXOR_ASSIGN:
    case TK::LSHIFT_ASSIGN: case TK::RSHIFT_ASSIGN:
        return true;
    default:
        return false;
    }
}

/* Low-precedence logical xor: both operands are evaluated exactly once,
   left to right, and the result is a real boolean (1 / ""), like perl's
   `A xor B`. There is no xor op in codegen, so desugar to !( !A == !B ). */
static NodePtr makeLogicalXor(NodePtr lhs, NodePtr rhs, int line) {
    return makeUnary("!", makeBin("==", makeUnary("!", std::move(lhs), line),
                                        makeUnary("!", std::move(rhs), line), line), line);
}

Parser::Parser(std::vector<Token> tokens) : toks_(std::move(tokens)) {
    /* D317: `, =>` is just `,`. A fat arrow immediately after a comma is a
       no-op separator — real perl parses `f("a", => "b")` exactly as
       `f("a", "b")` (the `=>` produces no value and quotes nothing; a leading
       `=>` with no preceding comma is a syntax error, and the comma keeps the
       bareword before it a sub call: `f(a, => b)` == `f(a(), b)`). Mojo's own
       code writes `$app->helper('reply.exception', => sub { ... })`, which hit
       a hard "unexpected token '=>'" because every list loop here consumes a
       separator with `match(COMMA) || match(FATARROW)` and then chokes on the
       stray `=>` starting the next element. Dropping the redundant `=>` lets
       every one of those loops parse the shape uniformly; done here (the one
       place every token stream — main file, inlined modules, probes — passes
       through) so no individual call site needs touching. */
    {
        std::vector<Token> kept;
        kept.reserve(toks_.size());
        for (size_t i = 0; i < toks_.size(); i++) {
            if (toks_[i].kind == TK::FATARROW && !kept.empty() && kept.back().kind == TK::COMMA)
                continue;   /* redundant `=>` right after `,` */
            kept.push_back(toks_[i]);
        }
        toks_ = std::move(kept);
    }
    /* D299f: a sub the program defines (`sub max { ... }`) wins over the
       List::Util names the lexer makes keywords. Per package (linear
       `package NAME` tracking): those tokens become plain identifiers. */
    auto listUtilKw = [](TK k) {
        return k == TK::KW_SUM || k == TK::KW_MIN || k == TK::KW_MAX || k == TK::KW_FIRST ||
               k == TK::KW_ANY || k == TK::KW_ALL || k == TK::KW_NONE || k == TK::KW_UNIQ ||
               k == TK::KW_REDUCE;
    };
    /* #11: every named sub (constants are injected as `sub NAME {...}`),
       so `NAME->(...)` calls NAME and then the code ref it returns */
    {
        std::string dpkg = "main";
        for (size_t i = 0; i + 1 < toks_.size(); i++) {
            if (toks_[i].kind == TK::KW_PACKAGE) { dpkg = toks_[i + 1].text; continue; }
            if (toks_[i].kind == TK::KW_SUB && toks_[i + 1].kind == TK::IDENT) {
                const std::string &nm = toks_[i + 1].text;
                declaredSubs_.insert(nm.find("::") != std::string::npos ? nm : dpkg + "::" + nm);
            }
        }
    }
    /* #11: a sub installed by a glob assignment in BEGIN (Pod::Simple's
       `BEGIN { *DEBUG = sub () {0} unless defined &DEBUG }`) exists before
       the rest of the file compiles, so a later bare `DEBUG` is a call. */
    {
        std::string bpkg = "main";
        for (size_t i = 0; i < toks_.size(); i++) {
            if (toks_[i].kind == TK::KW_PACKAGE && i + 1 < toks_.size()) bpkg = toks_[i + 1].text;
            if (toks_[i].kind != TK::KW_BEGIN || i + 1 >= toks_.size() ||
                toks_[i + 1].kind != TK::LBRACE) continue;
            int depth = 0;
            size_t j = i + 1;
            for (; j < toks_.size(); j++) {
                TK k = toks_[j].kind;
                if (k == TK::LBRACE) depth++;
                else if (k == TK::RBRACE && --depth == 0) break;
                else if (k == TK::STAR && j + 3 < toks_.size() &&
                         toks_[j + 1].kind == TK::IDENT && toks_[j + 2].kind == TK::ASSIGN &&
                         (toks_[j + 3].kind == TK::KW_SUB || toks_[j + 3].kind == TK::BACKSLASH)) {
                    const std::string &nm = toks_[j + 1].text;
                    std::string q = nm.find("::") != std::string::npos ? nm : bpkg + "::" + nm;
                    beginGlobSubs_.insert(q);
                    if (toks_[j + 3].kind == TK::KW_SUB && j + 5 < toks_.size() &&
                        toks_[j + 4].kind == TK::LPAREN && toks_[j + 5].kind == TK::RPAREN)
                        beginGlobConsts_.insert(q);
                }
            }
            i = j;
        }
    }
    std::set<std::string> userSubs;   /* "pkg\x01name" */
    std::vector<std::string> pkgAt(toks_.size());
    std::string pkg = "main";
    bool any = false;
    for (size_t i = 0; i < toks_.size(); i++) {
        if (toks_[i].kind == TK::KW_PACKAGE && i + 1 < toks_.size()) pkg = toks_[i + 1].text;
        pkgAt[i] = pkg;
        if (toks_[i].kind == TK::KW_SUB && i + 2 < toks_.size() && listUtilKw(toks_[i + 1].kind) &&
            (toks_[i + 2].kind == TK::LBRACE || toks_[i + 2].kind == TK::LPAREN ||
             toks_[i + 2].kind == TK::COLON)) {
            userSubs.insert(pkg + "\x01" + toks_[i + 1].text);
            any = true;
        }
    }
    if (!any) return;
    for (size_t i = 0; i < toks_.size(); i++)
        if (listUtilKw(toks_[i].kind) && userSubs.count(pkgAt[i] + "\x01" + toks_[i].text) &&
            !(i + 1 < toks_.size() && toks_[i + 1].kind == TK::FATARROW))
            toks_[i].kind = TK::IDENT;
}

NodePtr Parser::parseExprFromTokens(std::vector<Token> tokens) {
    tokens.push_back({TK::EOF_TOK, "", 0});
    Parser p(std::move(tokens));
    return p.parseExpr();
}

NodePtr Parser::parseExprFromTokens(std::vector<Token> tokens,
                                    const std::map<std::string, NodePtr> *consts) {
    if (!consts || consts->empty())
        return parseExprFromTokens(std::move(tokens));
    tokens.push_back({TK::EOF_TOK, "", 0});
    Parser p(std::move(tokens));
    p.setConstMapView(consts); /* deep-cloned view; parsePrimary clones on use */
    return p.parseExpr();
}

/* D128: the one place that decides how a parse error is prefixed. The
   erroring (current) token carries the registered name of the file it was
   lexed from (Token::file); when that tag is non-null and different from
   the main script's, the error belongs to an inlined module — report the
   module's own file name and its *internal* line number, since that is
   the only frame the user can act on (the module's numbering bears no
   relation to the combined stream the parser sees). Main-script and
   untagged/synthetic tokens keep the exact legacy "Parse error line N: "
   format, which existing tests and tooling match on. */
std::string Parser::parseErrPrefix(int line) const {
    /* D360: bounds-check like cur() — a parse error reported at the very end
       of the token stream (pos_ == size) must not index toks_ out of bounds
       and abort. Reached while compiling the autoconf modules once D358
       resolved their @INC (the underlying parse error was being masked by
       this crash). */
    const Token &t = pos_ < toks_.size() ? toks_[pos_] : toks_.back();
    if (t.file && t.file != mainFileTag_)
        return "Parse error in " + std::string(t.file) + " line " +
               std::to_string(line) + ": ";
    return "Parse error line " + std::to_string(line) + ": ";
}

NodePtr Parser::parseInterpString(const std::string &raw, int line, const std::string &pkg) {
    Parser p({});
    p.currentPackage_ = pkg;
    return p.parseStringInterp(raw, line);
}

NodeList Parser::parseExprListFromTokens(std::vector<Token> tokens) {
    tokens.push_back({TK::EOF_TOK, "", 0});
    Parser p(std::move(tokens));
    NodeList args;
    while (!p.check(TK::EOF_TOK)) {
        args.push_back(p.parseExpr());
        if (!p.match(TK::COMMA)) break;
    }
    return args;
}

/* D299b: a character string's internal form is UTF-8. An escape below
   0x100 (`\x{e9}`) left a raw byte next to the source's UTF-8 (`use utf8`)
   or a wide escape: a byte that does not start a valid UTF-8 sequence is
   that Latin-1 character, re-encoded. */
static std::string normalizeCharString(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 4);
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        int len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3
                : (c & 0xF8) == 0xF0 ? 4 : 0;
        bool ok = len > 0 && i + len <= n && !(len == 2 && c < 0xC2);
        for (int k = 1; ok && k < len; k++)
            if (((unsigned char)s[i + k] & 0xC0) != 0x80) ok = false;
        if (ok) { out.append(s, i, (size_t)len); i += (size_t)len; continue; }
        out += (char)(0xC0 | (c >> 6));
        out += (char)(0x80 | (c & 0x3F));
        i++;
    }
    return out;
}

NodePtr Parser::litStr(std::string s, int line) {
    bool chars = utf8Enabled_ || strWide_;
    if (chars && !strWide_) {
        /* `use utf8` with only escape bytes >= 0x80 (`"\x{e9}"`, no UTF-8
           source characters): a byte string, as in perl */
        bool high = false, multi = false;
        for (size_t i = 0; i < s.size(); i++) {
            unsigned char c = (unsigned char)s[i];
            if (c < 0x80) continue;
            high = true;
            if (c >= 0xC2 && c <= 0xF4 && i + 1 < s.size() &&
                ((unsigned char)s[i + 1] & 0xC0) == 0x80) multi = true;
        }
        if (high && !multi) return makeStr(std::move(s), line);
    }
    auto n = makeStr(chars ? normalizeCharString(s) : std::move(s), line);
    if (chars) n->ival = 1;
    return n;
}

Token &Parser::cur()                { return pos_ < toks_.size() ? toks_[pos_] : toks_.back(); }
Token &Parser::peek(int off)        { size_t p = pos_ + off; return p < toks_.size() ? toks_[p] : toks_.back(); }
bool   Parser::check(TK k)  const  { return pos_ < toks_.size() && toks_[pos_].kind == k; }
bool   Parser::checkIdent(const std::string &s) const {
    return pos_ < toks_.size() && toks_[pos_].kind == TK::IDENT && toks_[pos_].text == s;
}
Token Parser::advance()             { return toks_[pos_++]; }
bool  Parser::match(TK k)          { if (check(k)) { pos_++; return true; } return false; }
Token Parser::consume(TK k, const char *msg) {
    if (!check(k)) {
        std::ostringstream os;
        os << parseErrPrefix(cur().line) << "expected " << (msg ? msg : "token")
           << " but got '" << cur().text << "'";
        throw std::runtime_error(os.str());
    }
    return advance();
}

/* ── program ─────────────────────────────────────────────────────────────── */

/* perl gives `(LIST) = split ...` with no LIMIT an implicit LIMIT of one
   more than the number of scalars in LIST, when LIST holds only scalars:
   `my ($a, $b, $c) = split /,/, "x,,"` keeps the empty fields ($b and $c
   are "", not undef) and `() = split` yields one field. */
static bool scalarTargets(const Node &n, long long &count) {
    switch (n.kind) {
    case NK::ScalarVar: case NK::ArrayElem: case NK::HashElem:
    case NK::ArrowDeref: case NK::UndefLit:
        count++;
        return true;
    case NK::ArrayLit:
        for (auto &a : n.args)
            if (!a || !scalarTargets(*a, count)) return false;
        return true;
    case NK::My:
        if (n.left) return scalarTargets(*n.left, count);
        if (!n.args.empty()) {
            for (auto &a : n.args)
                if (!a || !scalarTargets(*a, count)) return false;
            return true;
        }
        if (!n.name.empty() && n.sval.empty()) { count++; return true; }
        return false;
    default:
        return false;
    }
}

static void splitImplicitLimit(Node &n) {
    if (n.kind == NK::Assign && n.left && n.right &&
        n.right->kind == NK::SplitFunc && n.right->args.empty() &&
        n.left->kind == NK::ArrayLit) {
        long long count = 0;
        if (scalarTargets(*n.left, count))
            n.right->args.push_back(makeInt(count + 1, n.line));
    }
    for (Node *c : {n.left.get(), n.right.get(), n.cond.get(), n.body.get(),
                    n.init.get(), n.step.get(), n.contBlock.get()})
        if (c) splitImplicitLimit(*c);
    for (auto &a : n.args) if (a) splitImplicitLimit(*a);
    for (auto &b : n.branches) {
        if (b.cond) splitImplicitLimit(*b.cond);
        if (b.body) splitImplicitLimit(*b.body);
    }
}

NodePtr Parser::parseProgram() {
    NodeList stmts;
    std::string lastFile;            /* "" = the main script */
    while (!check(TK::EOF_TOK)) {
        /* D299d: `use warnings` is file-scoped; inlined modules precede the
           main script in one token stream. Mark each change of source file
           so codegen keeps a separate warnings state per file. */
        if (cur().file && cur().file != lastFile) {
            auto m = std::make_unique<Node>();
            m->kind = NK::WarningsStmt; m->sval = "file"; m->name = cur().file;
            m->line = cur().line;
            stmts.push_back(std::move(m));
            lastFile = cur().file;
        } else if (!cur().file && !lastFile.empty() && cur().line > 0) {
            auto m = std::make_unique<Node>();
            m->kind = NK::WarningsStmt; m->sval = "file"; m->name = "";
            m->line = cur().line;
            stmts.push_back(std::move(m));
            lastFile.clear();
        }
        /* D125: `use`/`no` handling now lives in its own method, shared
           with parseStmt() so pragmas/module-`use`s inside any nested
           scope parse the same way the file top-level ones always did. */
        if (check(TK::KW_USE) ||
            (cur().kind == TK::IDENT && cur().text == "no")) {
            auto useStmt = parseUseNoStmt();
            /* Flatten: parseUseNoStmt returns a Block whose args hold the
               statement(s) produced by one use/no statement (0..n). */
            if (useStmt && useStmt->kind == NK::Block)
                for (auto &s : useStmt->args) stmts.push_back(std::move(s));
            else if (useStmt) stmts.push_back(std::move(useStmt));
            continue;
        }
        stmts.push_back(parseStmt());
    }
    for (auto &st : stmts) if (st) splitImplicitLimit(*st);
    appendNativeWrappers(stmts);
    return makeBlock(std::move(stmts), 1);
}

/* D301: `\&NAME` of a native module function (POSIX::floor, an imported
   List::Util max) needs a sub to point at. Remember the module function;
   appendNativeWrappers defines the sub. */
void Parser::noteNativeRef(const std::string &name) {
    if (!nativeTarget_) return;
    std::string q = name;
    if (q.rfind("::", 0) == 0) q = "main" + q;
    else if (q.find("::") == std::string::npos) q = currentPackage_ + "::" + q;
    auto it = nativeTarget_->find(q);
    if (it != nativeTarget_->end()) nativeWraps_.insert(it->second);
}

/* D301: one sub per native function taken as a code value, named
   __PERLC_NATIVE__::M::f (codegen points \&M::f / \&Pkg::f and the
   method table at it). A native call takes its arguments as written, so
   the wrapper spells out $_[0].. for the usual counts and passes @_
   beyond that. */
static void collectUniversalCan(const Node &n, std::set<std::string> &out) {
    if (n.kind == NK::Call && n.name == "UNIVERSAL::can" && n.args.size() > 1 &&
        n.args[1] && n.args[1]->kind == NK::StringLit)
        out.insert(n.args[1]->sval);
    for (const Node *c : {n.left.get(), n.right.get(), n.cond.get(), n.body.get(),
                          n.init.get(), n.step.get(), n.contBlock.get()})
        if (c) collectUniversalCan(*c, out);
    for (auto &a : n.args) if (a) collectUniversalCan(*a, out);
    for (auto &b : n.branches) {
        if (b.cond) collectUniversalCan(*b.cond, out);
        if (b.body) collectUniversalCan(*b.body, out);
    }
}

void Parser::appendNativeWrappers(NodeList &stmts) {
    if (!nativeTarget_) return;
    for (auto &st : stmts) if (st) collectUniversalCan(*st, canNames_);
    for (auto &nm : canNames_)
        for (auto &kv : *nativeTarget_) {
            const std::string &k = kv.first;
            if (k.size() > nm.size() + 2 && k.compare(k.size() - nm.size(), nm.size(), nm) == 0 &&
                k.compare(k.size() - nm.size() - 2, 2, "::") == 0)
                nativeWraps_.insert(kv.second);
        }
    if (nativeWraps_.empty()) return;
    std::string src;
    for (auto &f : nativeWraps_) {
        src += "sub __PERLC_NATIVE__::" + f + " {\n";
        for (int k = 0; k <= 3; k++) {
            src += "    return " + f + "(";
            for (int i = 0; i < k; i++) src += (i ? ", $_[" : "$_[") + std::to_string(i) + "]";
            src += ") if @_ == " + std::to_string(k) + ";\n";
        }
        src += "    return " + f + "(@_);\n}\n";
    }
    Lexer lex(src);
    Parser p(lex.tokenize());
    p.setProtoMap(protoMap_);
    auto prog = p.parseProgram();
    /* Insert at the FRONT, not the back. These wrapper subs are
       position-independent (registered in the entry block, referenced by
       name from codegen), but appending them AFTER the file's own trailing
       `1;` makes a SubDef the program's LAST statement — and emitBlockLast
       captures no value from a trailing sub declaration, so a `do FILE` /
       `require` of the file returned undef instead of the `1;`. Real perl's
       `do FILE` on `1; sub f{};` returns 1 (a declaration does not reset
       the block value), so front-insertion — which keeps the file's real
       last statement last — is also the semantically correct placement. */
    NodeList wrappers;
    for (auto &st : prog->args)
        if (st && st->kind == NK::SubDef) wrappers.push_back(std::move(st));
    stmts.insert(stmts.begin(), std::make_move_iterator(wrappers.begin()),
                 std::make_move_iterator(wrappers.end()));
}

/* D125: `use MODULE ...` / `use PRAGMA ...` / `no PRAGMA ...` — the whole
   statement handling extracted verbatim from parseProgram() so nested
   block/sub bodies (which parse through parseStmt()) can also contain
   use/no statements, as real Perl allows (scoping is per-enclosing-lexical-
   scope in real Perl; perlc's runtime effect for the few pragmas it
   models is the acceptance criterion — WarningsStmt etc. emit the same
   nodes the file-top path always did, and ignored pragmas stay no-ops).
   Module inlining still happens earlier, in main.cpp's inlineModules()
   token pass (it runs over the *whole* combined token stream regardless
   of statement nesting), so a `use Some::Module;` inside a sub behaves
   like the file-top form. */
NodePtr Parser::parseUseNoStmt() {
    NodeList stmts;
    do {
    if (check(TK::KW_USE)) {
            int line = cur().line;
            advance(); /* consume 'use' */
            /* use parent 'Base'  or  use base 'Base'  or  use parent qw(...) */
            if (check(TK::IDENT) &&
                (cur().text == "parent" || cur().text == "base")) {
                advance();
                /* skip optional -norequire flag (and trailing comma) */
                if (check(TK::MINUS)) {
                    advance(); /* skip - */
                    if (check(TK::IDENT)) advance(); /* skip norequire */
                    match(TK::COMMA); /* skip comma before parent list */
                }
                std::vector<std::string> parents;
                if (check(TK::QWORDS)) {
                    std::istringstream iss(cur().text); advance();
                    std::string w;
                    while (iss >> w) parents.push_back(w);
                } else if (check(TK::STRING)) {
                    parents.push_back(cur().text); advance();
                }
                match(TK::SEMI);
                for (auto &p : parents) {
                    auto n = std::make_unique<Node>();
                    n->kind = NK::SetIsa;
                    n->name = currentPackage_; /* child */
                    n->sval = p;               /* parent */
                    n->line = line;
                    stmts.push_back(std::move(n));
                }
                continue;
            }
            /* use v5.36 / use 5.036 — feature bundle. ≥5.12 ~ strict;
               ≥5.20 signatures; ≥5.36 warnings. Unknown features ignored. */
            auto applyVersion = [&](int major, int minor) {
                if (major > 5 || (major == 5 && minor >= 12)) {
                    /* strict is a no-op parser-wise (we already require my/our) */
                }
                if (major > 5 || (major == 5 && minor >= 20))
                    signaturesEnabled_ = true;
                if (major > 5 || (major == 5 && minor >= 36)) {
                    auto w = std::make_unique<Node>();
                    w->kind = NK::WarningsStmt; w->sval = "enable"; w->line = line;
                    stmts.push_back(std::move(w));
                }
            };
            if (check(TK::IDENT) && cur().text.size() >= 2 &&
                cur().text[0] == 'v' && isdigit((unsigned char)cur().text[1])) {
                std::string vs = cur().text; advance(); /* v5 */
                int major = 0, minor = 0;
                try { major = std::stoi(vs.substr(1)); } catch (...) { major = 5; }
                if (match(TK::DOT) && check(TK::INT)) {
                    try { minor = std::stoi(cur().text); } catch (...) {}
                    advance();
                } else if (check(TK::FLOAT)) {
                    /* v5 then .36 as float token ".36" — unlikely; handle 5.36 */
                    advance();
                }
                while (!check(TK::SEMI) && !check(TK::EOF_TOK)) advance();
                match(TK::SEMI);
                applyVersion(major, minor);
                continue;
            }
            if (check(TK::FLOAT) || (check(TK::INT) && peek(1).kind == TK::DOT)) {
                /* use 5.036;  or  use 5.36; */
                int major = 5, minor = 0;
                if (check(TK::FLOAT)) {
                    double v = 0;
                    try { v = std::stod(cur().text); } catch (...) {}
                    advance();
                    major = (int)v;
                    /* 5.036 → minor 36; 5.36 → minor 36 */
                    double frac = v - major;
                    minor = (int)(frac * 1000 + 0.5);
                    if (minor >= 100 && minor % 10 == 0) minor /= 10;
                    if (minor >= 100) minor /= 10; /* 5.036 → 36 */
                } else {
                    try { major = std::stoi(cur().text); } catch (...) {}
                    advance();
                    if (match(TK::DOT) && check(TK::INT)) {
                        try { minor = std::stoi(cur().text); } catch (...) {}
                        advance();
                    }
                }
                while (!check(TK::SEMI) && !check(TK::EOF_TOK)) advance();
                match(TK::SEMI);
                applyVersion(major, minor);
                continue;
            }
            /* use feature 'signatures' / qw(signatures say) */
            if (check(TK::IDENT) && cur().text == "feature") {
                advance();
                auto enableFeat = [&](const std::string &f) {
                    if (f == "signatures") signaturesEnabled_ = true;
                };
                if (check(TK::QWORDS)) {
                    std::istringstream iss(cur().text); advance();
                    std::string w;
                    while (iss >> w) enableFeat(w);
                } else if (check(TK::STRING)) {
                    enableFeat(cur().text); advance();
                } else if (match(TK::LPAREN)) {
                    while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
                        if (check(TK::STRING) || check(TK::IDENT)) {
                            enableFeat(cur().text); advance();
                        } else advance();
                        match(TK::COMMA);
                    }
                    match(TK::RPAREN);
                }
                match(TK::SEMI);
                continue;
            }
            /* D56: `use warnings` / `use warnings 'CATEGORY'` pragma */
            if (check(TK::KW_WARNINGS) ||
                (check(TK::IDENT) && cur().text == "warnings")) {
                advance(); /* consume 'warnings' */
                auto n = std::make_unique<Node>();
                n->kind = NK::WarningsStmt;
                n->sval = "enable";
                n->line = line;
                /* D299d: a category: 'x', "x", qw(x y), and FATAL => ... */
                while (check(TK::STRING) || check(TK::QWORDS) || check(TK::IDENT)) {
                    std::string t = cur().text;
                    if (!t.empty() && t[0] == '\x01') t = t.substr(1);
                    if (!n->name.empty()) n->name += " ";
                    n->name += t;
                    advance();
                    if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
                }
                match(TK::SEMI);
                stmts.push_back(std::move(n));
                continue;
            }
            /* D97: `use overload '+' => \&add, '-' => \&sub, ...`
               Parse the op→method pairs and produce an OverloadStmt node.
               The pairs are: STRING/FAT_ARROW/RefSub or STRING/FAT_ARROW/STRING
               or bareword op names.  Also handles `fallback => 1` (ignored). */
            if (check(TK::IDENT) && cur().text == "overload") {
                advance(); /* consume 'overload' */
                auto n = std::make_unique<Node>();
                n->kind = NK::OverloadStmt;
                n->name = currentPackage_; /* the package where overload is declared */
                n->line = line;
                /* `use overload(...)` wraps the pairs. Stop before that
                   `)` so it is not parsed as another operator — otherwise
                   the following sub (`Pod::Simple::LinkSection::tack_on`)
                   is swallowed and its `}` is a parse error. */
                bool hp = match(TK::LPAREN);
                while (!check(TK::SEMI) && !check(TK::EOF_TOK) &&
                       !(hp && check(TK::RPAREN))) {
                    /* Parse the op key: could be a STRING, or a bareword
                       like +, -, *, etc. lexed as an operator token. */
                    std::string opKey;
                    /* Try string first */
                    if (check(TK::STRING)) {
                        opKey = cur().text; advance();
                    } else if (check(TK::IDENT)) {
                        /* bareword op name (e.g. "bool", "neg", "abs", "fallback") */
                        opKey = cur().text; advance();
                    } else {
                        /* operator tokens: +,-,*,/,% etc are lexed as various
                           TK kinds. Read the raw token text. */
                        opKey = cur().text;
                        advance();
                    }
                    /* Skip fat arrow or regular comma */
                    if (check(TK::FATARROW)) advance();
                    /* Parse the value: \&name or a sub ref, or a bareword
                       method name, or a code block, or 1 (for fallback).
                       Method names may be keywords (sub, length, etc.) or
                       barewords — accept any non-delimiter token with text. */
                    std::string methodName;
                    if (check(TK::BACKSLASH)) {
                        advance(); /* skip \ */
                        if (check(TK::AND)) advance(); /* skip & */
                        /* Accept any token with text as the method name */
                        if (cur().text.size() > 0 &&
                            !check(TK::FATARROW) && !check(TK::COMMA) &&
                            !check(TK::SEMI) && !check(TK::EOF_TOK)) {
                            methodName = cur().text; advance();
                        }
                    } else if (check(TK::AND)) {
                        /* &name without \ */
                        advance(); /* skip & */
                        if (cur().text.size() > 0 &&
                            !check(TK::FATARROW) && !check(TK::COMMA) &&
                            !check(TK::SEMI) && !check(TK::EOF_TOK)) {
                            methodName = cur().text; advance();
                        }
                    } else if (check(TK::KW_SUB) &&
                               pos_ + 1 < toks_.size() &&
                               toks_[pos_ + 1].kind == TK::LBRACE) {
                        /* anonymous-sub overload value, `sub { BODY }` —
                           Mojo::File's `'""' => sub { ${$_[0]} }`, Path::Tiny,
                           most of Mojo. The overload dispatch calls the handler
                           BY NAME (perl_call_named_sub), so compile the block as
                           a generated named sub in this package and register that
                           name. Previously `sub` was grabbed as the method name
                           and the block was orphaned: the overload registered a
                           nonexistent sub, so stringification returned empty (or
                           a multi-statement body was a parse error). */
                        advance(); /* consume KW_SUB */
                        consume(TK::LBRACE, "{");
                        ++subDepth_;
                        NodeList ovlBody;
                        while (!check(TK::RBRACE) && !check(TK::EOF_TOK))
                            ovlBody.push_back(parseStmt());
                        --subDepth_;
                        consume(TK::RBRACE, "}");
                        static int s_anonOvlSeq = 0;
                        std::string genName =
                            "__PERLC_ANON_OVL_" + std::to_string(++s_anonOvlSeq);
                        std::string subName = genName;
                        if (!currentPackage_.empty() && currentPackage_ != "main")
                            subName = currentPackage_ + "::" + genName;
                        auto ovlSub = std::make_unique<Node>();
                        ovlSub->kind = NK::SubDef;
                        ovlSub->name = subName;
                        ovlSub->line = line;
                        ovlSub->body = makeBlock(std::move(ovlBody), line);
                        stmts.push_back(std::move(ovlSub));
                        methodName = subName;
                    } else if (check(TK::IDENT) || check(TK::STRING) ||
                               (cur().text.size() > 0 &&
                                !check(TK::FATARROW) && !check(TK::COMMA) &&
                                !check(TK::SEMI) && !check(TK::EOF_TOK) &&
                                !check(TK::LBRACE))) {
                        /* bareword method name, string, or keyword */
                        methodName = cur().text; advance();
                    } else {
                        /* fallback => 1 or similar — skip the value */
                        advance();
                    }
                    /* Store the pair.  Skip fallback (not an operator). */
                    if (opKey != "fallback" && !methodName.empty()) {
                        auto opNode   = makeStr(opKey, line);
                        auto methodNode = makeStr(methodName, line);
                        n->args.push_back(std::move(opNode));
                        n->args.push_back(std::move(methodNode));
                    }
                    match(TK::COMMA);
                }
                if (hp) match(TK::RPAREN);
                match(TK::SEMI);
                stmts.push_back(std::move(n));
                continue;
            }
            /* use experimental 'signatures' — same as use feature 'signatures' */
            if (check(TK::IDENT) && cur().text == "experimental") {
                advance();
                auto enableExp = [&](const std::string &f) {
                    if (f == "signatures") signaturesEnabled_ = true;
                };
                if (check(TK::QWORDS)) {
                    std::istringstream iss(cur().text); advance();
                    std::string w;
                    while (iss >> w) enableExp(w);
                } else if (check(TK::STRING) || check(TK::IDENT)) {
                    enableExp(cur().text); advance();
                    while (match(TK::COMMA) && (check(TK::STRING) || check(TK::IDENT))) {
                        enableExp(cur().text); advance();
                    }
                }
                match(TK::SEMI);
                continue;
            }
            if (check(TK::IDENT) && cur().text == "threads::shared")
                threadsShared_ = true;   /* D299: share/shared_clone/is_shared; falls through */
            if (check(TK::IDENT) && cur().text == "English") {
                englishEnabled_ = true;
                while (!check(TK::SEMI) && !check(TK::EOF_TOK)) advance();
                match(TK::SEMI);
                continue;
            }
            if (check(TK::IDENT) && cur().text == "autodie") {
                autodieEnabled_ = true;
                while (!check(TK::SEMI) && !check(TK::EOF_TOK)) advance();
                match(TK::SEMI);
                continue;
            }
            if (check(TK::IDENT) && cur().text == "Fatal") {
                autodieEnabled_ = true;
                while (!check(TK::SEMI) && !check(TK::EOF_TOK)) advance();
                match(TK::SEMI);
                continue;
            }
            /* use open qw(:std :encoding(UTF-8)) / :utf8 */
            if (check(TK::KW_OPEN) || (check(TK::IDENT) && cur().text == "open")) {
                advance();
                while (!check(TK::SEMI) && !check(TK::EOF_TOK)) {
                    if (check(TK::QWORDS) || check(TK::STRING) || check(TK::IDENT)) {
                        std::string t = cur().text;
                        if (t.find("utf8") != std::string::npos ||
                            t.find("encoding") != std::string::npos ||
                            t.find(":std") != std::string::npos)
                            openStdUtf8_ = true;
                    }
                    advance();
                }
                match(TK::SEMI);
                continue;
            }
            /* use utf8 — subsequent string literals are character strings */
            if (check(TK::IDENT) && cur().text == "utf8") {
                advance();
                utf8Enabled_ = true;
                while (!check(TK::SEMI) && !check(TK::EOF_TOK)) advance();
                match(TK::SEMI);
                continue;
            }
            /* Skip every other `use`. A semicolon inside a balanced
               brace/paren/bracket is part of the statement (`use if
               do { no integer; "$]" <= 5.006 }, 'utf8'` — Pod::Simple::
               BlackBox). Stopping at the first `;` left `, 'utf8'`
               behind as a parse error. */
            {
                int depth = 0;
                while (!check(TK::EOF_TOK)) {
                    if (check(TK::LBRACE) || check(TK::LPAREN) || check(TK::LBRACKET)) {
                        depth++; advance(); continue;
                    }
                    if (check(TK::RBRACE) || check(TK::RPAREN) || check(TK::RBRACKET)) {
                        if (depth > 0) depth--;
                        advance(); continue;
                    }
                    if (check(TK::SEMI) && depth == 0) break;
                    advance();
                }
                match(TK::SEMI);
            }
            continue;
        }
        /* D48/D91: `no PRAGMA` (e.g. `no strict;`, `no warnings;`,
            `no warnings 'CATEGORY';`) — silently ignored, matching Perl's
            no-op for unrecognized pragmas. Handles both bare `no IDENT`
            and `no IDENT 'arg'` forms. Skip past `;`. */
        if (cur().kind == TK::IDENT && cur().text == "no") {
            advance(); /* consume "no" */
            /* D56: `no warnings` / `no warnings 'uninitialized'` */
            if (check(TK::KW_WARNINGS) ||
                (check(TK::IDENT) && cur().text == "warnings")) {
                advance(); /* consume 'warnings' */
                auto n = std::make_unique<Node>();
                n->kind = NK::WarningsStmt;
                n->sval = "disable";
                n->line = cur().line;
                /* D299d: a category: 'x', "x", qw(x y), and FATAL => ... */
                while (check(TK::STRING) || check(TK::QWORDS) || check(TK::IDENT)) {
                    std::string t = cur().text;
                    if (!t.empty() && t[0] == '\x01') t = t.substr(1);
                    if (!n->name.empty()) n->name += " ";
                    n->name += t;
                    advance();
                    if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
                }
                match(TK::SEMI);
                stmts.push_back(std::move(n));
                continue;
            } else if (check(TK::IDENT) && cur().text == "utf8") {
                advance();
                utf8Enabled_ = false;
                match(TK::SEMI);
                continue;
            } else if (!check(TK::SEMI) && !check(TK::EOF_TOK)) {
                /* `no MODULE` (or a pragma such as strict/integer/feature that has
                   no importMap entry, so this is a no-op). Perl calls
                   `MODULE->unimport(LIST)` at compile time, removing the imported
                   names from the caller's namespace for the rest of the enclosing
                   block. perlc models import() as a package-scoped compile-time
                   map (importMap_), so unimport() erases LIST from the current
                   package's bucket; because the parser resolves bareword calls
                   eagerly in source order, a name parsed after the `no` no longer
                   resolves unqualified (matching Perl's "symbol removed"), while
                   earlier calls keep resolving. Bare `no MODULE` (no LIST) erases
                   nothing, matching Perl's default-Exporter unimport. */
                advance(); /* module (or pragma) name */
                if (check(TK::QWORDS)) {
                    std::istringstream iss(cur().text);
                    std::string w;
                    while (iss >> w) unimportName(w);
                    advance();
                }
                /* Skip optional argument string, e.g. `no Module 'arg'` */
                if (check(TK::STRING)) advance();
                match(TK::SEMI);
                continue;
            }
            match(TK::SEMI); continue;
        }
        break;
    } while (0);
    /* Fully-ignored use/no statements produce an empty statement block —
       the caller (parseProgram/parseStmt) splices the Block's args into
       its own statement list, and an empty arg list is a no-op. */
    return makeBlock(std::move(stmts), 1);
}

/* ── statements ──────────────────────────────────────────────────────────── */

/* Token lookahead for map/grep/sort's `{` and for a `{` in statement
   position: real Perl decides between a BLOCK and an anon-hash
   constructor. Hash-like when the brace closes immediately (`{}`), or
   its top level contains a fat comma (`=>`) before any statement
   semicolon. A leading `%` is NOT enough: `%h = ()` is an ordinary
   statement, so `{ %Latin1 = (); my $k; while ... }` (Pod::Escapes) is
   a block. `{ %$h }` with no semicolon stays a constructor so
   `map { { %$h } }` still yields one hashref. A depth-1 `;` before any
   `=>` forces a block. */
bool Parser::scanBraceHashLike() {
    size_t i = pos_; /* cur() is the LBRACE */
    if (i >= toks_.size() || toks_[i].kind != TK::LBRACE) return false;
    i++; /* past { */
    if (i < toks_.size() && toks_[i].kind == TK::RBRACE) return true; /* {} */
    /* D299e: a statement keyword first is a block (`{ use warnings FATAL =>
       'all'; ... }`, `{ my %h = (a => 1); ... }`), whatever follows */
    if (i < toks_.size()) {
        TK f = toks_[i].kind;
        if (f == TK::KW_USE || f == TK::KW_MY || f == TK::KW_OUR || f == TK::KW_LOCAL ||
            f == TK::KW_IF || f == TK::KW_UNLESS || f == TK::KW_WHILE || f == TK::KW_UNTIL ||
            f == TK::KW_FOR || f == TK::KW_FOREACH || f == TK::KW_RETURN || f == TK::KW_SUB ||
            f == TK::KW_PACKAGE || (f == TK::IDENT && toks_[i].text == "no" &&
                                    i + 1 < toks_.size() && toks_[i + 1].kind != TK::FATARROW &&
                                    toks_[i + 1].kind != TK::COMMA))
            return false;
    }
    int depth = 1;
    bool leadingHash = i < toks_.size() && toks_[i].kind == TK::HASH;
    while (i < toks_.size()) {
        TK k = toks_[i].kind;
        if (k == TK::LBRACE || k == TK::LBRACKET || k == TK::LPAREN) depth++;
        else if (k == TK::RBRACE) {
            depth--;
            if (depth == 0) return leadingHash; /* `{ %$h }` */
        } else if (k == TK::RBRACKET || k == TK::RPAREN) depth--;
        else if (k == TK::FATARROW && depth == 1) return true;
        else if (k == TK::SEMI && depth == 1) return false;
        if (depth <= 0) return false;
        i++;
    }
    return leadingHash;
}

NodePtr Parser::parseBlock() {
    int line = cur().line;
    /* block-scoped package: a `package` declared inside the block reverts to
       the enclosing package on exit. Without this, `package Signatures;` inside
       a bare `{ ... }` block leaks — every sub declared after the block (even
       at file scope) is qualified with the wrong package, so a normal call
       becomes an unknown-bareword "predeclare" error (see zipdetails). */
    std::string savedPackage = currentPackage_;
    consume(TK::LBRACE, "{");
    NodeList stmts;
    while (!check(TK::RBRACE) && !check(TK::EOF_TOK))
        stmts.push_back(parseStmt());
    consume(TK::RBRACE, "}");
    currentPackage_ = savedPackage;
    return makeBlock(std::move(stmts), line);
}

/* D299f: a statement that follows one perlc ended without its `;` (a
   construct perlc reads differently from perl) is marked, so compile-time
   void warnings skip it. */
NodePtr Parser::parseStmt() {
    bool after = noSemi_;
    noSemi_ = false;
    NodePtr n = parseStmtInner();
    if (after && n && n->kind == NK::ExprStmt) n->name = "nosemi";
    return n;
}

NodePtr Parser::parseStmtInner() {
    int line = cur().line;

    /* A bare `;` is a legal null/empty statement in real Perl — most
       commonly seen right after a block-ending statement
       (`if (...) { ... };`, `while (...) { ... };`) where the `;` is
       redundant but not an error, or just stray `;;;` runs. The
       general expression-statement fallback below unconditionally
       calls parseExpr(), which has no case for a leading `;` token and
       fails with "unexpected token ';'". Swallow every run of bare
       `;` here (an empty FlatBlock — no args — is already a no-op
       elsewhere in this codegen) before any other dispatch runs. */
    if (check(TK::SEMI)) {
        while (check(TK::SEMI)) advance();
        auto n = std::make_unique<Node>(); n->kind = NK::FlatBlock; n->line = line;
        return n;
    }

    /* D125: `use MODULE` / `use PRAGMA` / `no PRAGMA` — previously only
       reachable from parseProgram()'s file-level statement loop, so a
       `use strict;` / `no warnings 'numeric';` inside any nested block or
       sub body was a hard parse error ("unexpected token 'warnings'"/
       "'use'"). parseUseNoStmt() is the exact same handling the file-top
       path always had, extracted verbatim and now shared by both entry
       points; module inlining itself happens earlier (main.cpp's
       inlineModules() token pass runs over the whole combined stream
       regardless of statement nesting), so a nested module-`use` behaves
       like the file-top form. */
    if (check(TK::KW_USE) ||
        (cur().kind == TK::IDENT && cur().text == "no")) {
        auto useStmt = parseUseNoStmt();
        if (useStmt && useStmt->kind == NK::Block) {
            /* Multi-statement (use parent → SetIsa per parent) or fully-
               ignored forms: splice contents into a FlatBlock so every
               produced node still runs, in order, in the current scope. */
            auto fb = std::make_unique<Node>(); fb->kind = NK::FlatBlock;
            for (auto &s : useStmt->args) fb->args.push_back(std::move(s));
            fb->line = line;
            return fb;
        }
        if (useStmt) return useStmt;
        return parseModifier(std::make_unique<Node>(), line); /* unreachable */
    }

    /* package Foo; — changes current package context for sub naming.
       D239: `package Foo v6.0.2;` / `package Foo 1.23;` also sets
       $Foo::VERSION. A v-string lexes as IDENT "v6" DOT number
       (DOT number)*; a plain number is one FLOAT or INT token.
       The block form `package Foo { }` is unchanged (next token is `{`). */
    if (check(TK::KW_PACKAGE)) {
        advance();
        currentPackage_ = cur().text; advance();
        std::string ver;
        if (check(TK::IDENT) && cur().text.size() >= 2 && cur().text[0] == 'v' &&
            std::isdigit(static_cast<unsigned char>(cur().text[1]))) {
            ver = cur().text;
            advance();
            while (check(TK::DOT) && pos_ + 1 < toks_.size() &&
                   (toks_[pos_ + 1].kind == TK::INT ||
                    toks_[pos_ + 1].kind == TK::FLOAT)) {
                advance(); /* dot */
                ver += ".";
                ver += cur().text;
                advance();
            }
        } else if (check(TK::FLOAT) || check(TK::INT)) {
            ver = cur().text;
            advance();
        }
        match(TK::SEMI);
        auto n = std::make_unique<Node>(); n->kind = NK::PackageStmt;
        n->sval = currentPackage_; n->name = ver; n->line = line;
        return n;
    }

    if (check(TK::KW_BEGIN)) {
        advance(); /* consume 'BEGIN' */
        auto body = parseBlock();
        auto n = std::make_unique<Node>(); n->kind = NK::BeginBlock; n->line = line;
        n->body = std::move(body);
        return n;
    }
    if (check(TK::KW_END)) {
        advance(); /* consume 'END' */
        auto body = parseBlock();
        auto n = std::make_unique<Node>(); n->kind = NK::EndBlock; n->line = line;
        n->body = std::move(body);
        return n;
    }
    if (check(TK::KW_MY) || check(TK::KW_OUR)) return parseMy();
    if (check(TK::KW_STATE)) {
        advance(); /* consume 'state' */
        /* `state @a` / `state %h` — real perl's state declares arrays and
           hashes just like scalars (perlsub "Persistent Private Variables";
           the feature must be in scope, which perlc always has). The sigil
           goes into name, the same convention NK::My uses ("@a"/"%h");
           codegen keeps the container in a per-callsite global so the
           initializer runs once and later calls see the same container.
           Found via Mojo::DynamicMethods' `state %dyn_methods;`. */
        std::string sigil;
        if (check(TK::ARRAY))     { sigil = "@"; advance(); }
        else if (check(TK::HASH)) { sigil = "%"; advance(); }
        else consume(TK::SCALAR, "$");
        std::string varName = cur().text; advance();
        auto n = std::make_unique<Node>(); n->kind = NK::StateDecl;
        n->name = sigil + varName; n->line = line;
        if (match(TK::ASSIGN))
            n->left = parseLowNot();
        return parseModifier(std::move(n), line);
    }
    /* #11: `local our $x = 1;` / `local our ($a, @b);` (File::Find,
       Type::Tiny) is `our` (the declaration) and then `local` of the same
       variables: rewrite the tokens to `our VARS; local VARS ...`. */
    if (check(TK::KW_LOCAL) && peek(1).kind == TK::KW_OUR) {
        size_t b = pos_ + 2, e = b;
        if (e < toks_.size() && toks_[e].kind == TK::LPAREN) {
            int d = 0;
            for (; e < toks_.size(); e++) {
                if (toks_[e].kind == TK::LPAREN) d++;
                else if (toks_[e].kind == TK::RPAREN && --d == 0) { e++; break; }
            }
        } else if (e < toks_.size()) {
            std::string sig = toks_[e].text;
            e++;
            if ((sig == "$" || sig == "@" || sig == "%") && e < toks_.size()) e++;
        }
        std::vector<Token> decl;
        decl.push_back(toks_[pos_ + 1]);                    /* our */
        decl.insert(decl.end(), toks_.begin() + b, toks_.begin() + e);
        Token semi = toks_[pos_]; semi.kind = TK::SEMI; semi.text = ";";
        decl.push_back(semi);
        toks_.erase(toks_.begin() + pos_ + 1);             /* local VARS ... */
        toks_.insert(toks_.begin() + pos_, decl.begin(), decl.end());
        return parseStmt();
    }
    if (check(TK::KW_LOCAL)) {
        advance(); /* consume 'local' */
        /* D129: local(VAR, VAR, ...) = EXPR — parenthesized list-form
           local, including the single-variable case (`local($_) =
           shift;`, found verbatim in real, unmodified Pod::Usage.pm).
           Desugars exactly like parseMy()'s identical `my (...)` list
           form just above: a FlatBlock of per-variable local-decl
           statements (no assignment on each), followed by one
           NK::Assign whose LHS is an ArrayLit of the now-localized
           variables — reusing the same, already-tested list-assignment
           codegen path `my (...)` uses (including D100's fix), so no
           codegen changes are needed here at all. */
        /* #11: `local($self->{cwd}) = cwd()` / `local($h{k})` — one element
           in the parens: the element form (D41/D169) without them */
        if (check(TK::LPAREN) && pos_ + 3 < toks_.size() && toks_[pos_ + 1].kind == TK::SCALAR &&
            toks_[pos_ + 1].text == "$" && toks_[pos_ + 2].kind == TK::IDENT &&
            (toks_[pos_ + 3].kind == TK::ARROW || toks_[pos_ + 3].kind == TK::LBRACE ||
             toks_[pos_ + 3].kind == TK::LBRACKET)) {
            int d = 0;
            size_t e = pos_;
            bool single = true;
            for (; e < toks_.size(); e++) {
                TK k = toks_[e].kind;
                if (k == TK::LPAREN || k == TK::LBRACE || k == TK::LBRACKET) d++;
                else if (k == TK::RPAREN || k == TK::RBRACE || k == TK::RBRACKET) { if (--d == 0) break; }
                else if (k == TK::COMMA && d == 1) single = false;
            }
            if (single && e < toks_.size() && toks_[e].kind == TK::RPAREN) {
                toks_.erase(toks_.begin() + e);
                toks_.erase(toks_.begin() + pos_);
            }
        }
        if (check(TK::LPAREN)) {
            advance();
            struct LocalVarDecl { std::string sigil; std::string name; };
            std::vector<LocalVarDecl> allVars;
            while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
                if (check(TK::ARRAY)) {
                    advance(); allVars.push_back({"@", cur().text}); advance();
                } else if (check(TK::HASH)) {
                    advance(); allVars.push_back({"%", cur().text}); advance();
                } else if (check(TK::SCALAR)) {
                    /* A fused control/special scalar ($^E, $#arr, $], $&, $1,
                       ${^GLOBAL_PERIOD}, ...) carries its name *inside* the one
                       SCALAR token, so the sigil and name are consumed by a
                       single advance. Only a bare `$` sigil is followed by a
                       separate IDENT/INT/`&` token carrying the name ($foo,
                       $::name, $1, $&). Consuming that extra token for a fused
                       scalar would swallow the list closer — the cause of the
                       `local ($^E)` / `my ($^E)` "expected )" error. */
                    std::string saved = cur().text;
                    advance();
                    if (saved == "$") { allVars.push_back({"$", cur().text}); advance(); }
                    else allVars.push_back({"$", saved});
                } else { advance(); continue; }
                if (!match(TK::COMMA)) break;
            }
            consume(TK::RPAREN, ")");
            NodePtr rhs;
            if (match(TK::ASSIGN)) rhs = parseLowNot();
            if (!rhs) rhs = consumeLowOrChain(nullptr);
            bool lowChain = rhs && atLowOrOp();   /* D150: (local (...) = X) or RHS */
            if (!lowChain) match(TK::SEMI);
            NodeList stmts;
            for (auto &vd : allVars) {
                auto decl = std::make_unique<Node>(); decl->line = line;
                decl->name = vd.name;
                if (vd.sigil == "@") decl->kind = NK::LocalArray;
                else if (vd.sigil == "%") decl->kind = NK::LocalHash;
                else decl->kind = NK::LocalStmt;
                stmts.push_back(std::move(decl));
            }
            if (rhs) {
                NodeList lhsList;
                for (auto &vd : allVars) {
                    if (vd.sigil == "@") {
                        auto av = std::make_unique<Node>(); av->kind = NK::ArrayVar;
                        av->name = vd.name; av->line = line;
                        lhsList.push_back(std::move(av));
                    } else if (vd.sigil == "%") {
                        auto hv = std::make_unique<Node>(); hv->kind = NK::HashVar;
                        hv->name = vd.name; hv->line = line;
                        lhsList.push_back(std::move(hv));
                    } else {
                        lhsList.push_back(makeScalar(vd.name, line));
                    }
                }
                auto lhsArr = std::make_unique<Node>(); lhsArr->kind = NK::ArrayLit;
                lhsArr->args = std::move(lhsList); lhsArr->line = line;
                auto asgn = std::make_unique<Node>(); asgn->kind = NK::Assign;
                asgn->left = std::move(lhsArr); asgn->right = std::move(rhs); asgn->line = line;
                auto es = std::make_unique<Node>(); es->kind = NK::ExprStmt;
                es->left = lowChain ? consumeLowOrChain(std::move(asgn)) : std::move(asgn);
                es->line = line;
                if (lowChain) match(TK::SEMI);
                stmts.push_back(std::move(es));
            }
            auto fb = std::make_unique<Node>(); fb->kind = NK::FlatBlock;
            fb->args = std::move(stmts); fb->line = line;
            return fb;
        }
        /* Key-list parser shared by the two `local @h{KEYS}` slice forms
           below: a comma-separated list, with a qw(...) spec spread into
           individual string keys (D137, same as the regular hash-slice
           parsers). inKeyContext_ makes bareword keys auto-quote like
           real perl's $h{foo} / @h{foo}. */
        auto parseLocalSliceKeys = [&](Node &slice, int line) {
            bool savedKey = inKeyContext_;
            inKeyContext_ = true;
            while (!check(TK::RBRACE) && !check(TK::EOF_TOK)) {
                if (check(TK::QWORDS)) {
                    std::istringstream ss(cur().text);
                    std::string w;
                    while (ss >> w) slice.args.push_back(makeStr(w, line));
                    advance();
                } else {
                    slice.args.push_back(parseExpr());
                }
                if (!match(TK::COMMA)) break;
            }
            inKeyContext_ = savedKey;
        };
        if (check(TK::ARRAY)) {  /* local @arr */
            advance();
            /* local @{$EXPR}{KEYS} [= VALUES] — a hash slice on a derefed
               ref (Mojolicious/Routes/Match.pm: `local @{$self->{captures}
               //= {}}{keys %$captures} = values %$captures;`). The base
               expr is stored in n.cond; the keys in n.args. */
            if (check(TK::LBRACE)) {
                advance();
                auto inner = parseExpr();
                consume(TK::RBRACE, "}");
                consume(TK::LBRACE, "{");
                auto n = std::make_unique<Node>(); n->kind = NK::LocalHashSlice;
                n->line = line;
                n->cond = std::move(inner);
                parseLocalSliceKeys(*n, line);
                consume(TK::RBRACE, "}");
                if (match(TK::ASSIGN)) n->left = parseLowNot();
                return parseModifier(std::move(n), line);
            }
            std::string arrName = cur().text; advance();
            /* local @NAME{KEYS} [= VALUES] — a hash slice on a named hash
               (Mojo/Server.pm: `local @ENV{qw(MOJO_APP_LOADER MOJO_EXE)} =
               (1, undef);`). */
            if (check(TK::LBRACE)) {
                advance();
                auto n = std::make_unique<Node>(); n->kind = NK::LocalHashSlice;
                n->line = line;
                n->name = arrName;
                parseLocalSliceKeys(*n, line);
                consume(TK::RBRACE, "}");
                if (match(TK::ASSIGN)) n->left = parseLowNot();
                return parseModifier(std::move(n), line);
            }
   auto n = std::make_unique<Node>(); n->kind = NK::LocalArray;
        n->name = arrName; n->line = line;
        if (match(TK::ASSIGN)) n->left = parseLowNot();
            return parseModifier(std::move(n), line);
        }
        if (check(TK::HASH)) {   /* local %hash */
            advance();
            std::string hashName = cur().text; advance();
  auto n = std::make_unique<Node>(); n->kind = NK::LocalHash;
        n->name = hashName; n->line = line;
        if (match(TK::ASSIGN)) n->left = parseLowNot();
            return parseModifier(std::move(n), line);
        }
        /* W29: `local *_ = \join(...)` (Text::ParseWords) — the typeglob
           form localizes the glob's SCALAR slot, which for *_ is the
           global $_. Same runtime treatment as `local $_`. */
        if (check(TK::STAR)) {
            advance();
            /* D324: `local *{EXPR} [= VALUE]` — a computed-typeglob local
               (Mojolicious/Plugin/EPRenderer.pm:38 `local *{"${ns}::_C"} =
               sub {$c};`, loaded unconditionally by Mojolicious's
               build_plugins). The name is an expression, stored in n.cond;
               codegen reuses D192's computed-glob assign (perl_glob_assign_sv).
               perlc's typeglob model has no save/restore for computed globs,
               so the assignment happens but the scope-exit restore does not —
               the D160 `local $ENV{...}` precedent for a local that assigns
               without restoring. */
            if (check(TK::LBRACE)) {
                advance(); /* { */
                auto n = std::make_unique<Node>(); n->kind = NK::LocalGlob;
                n->cond = parseExpr();
                consume(TK::RBRACE, "}");
                n->line = line;
                if (match(TK::ASSIGN)) n->left = parseLowNot();
                return parseModifier(std::move(n), line);
            }
            std::string globName = "_";
            if (check(TK::IDENT)) { globName = cur().text; advance(); }
            auto n = std::make_unique<Node>(); n->kind = NK::LocalGlob;
            n->name = globName; n->line = line;
            if (match(TK::ASSIGN)) n->left = parseLowNot();
            return parseModifier(std::move(n), line);
        }
        std::string fusedTxt = cur().text;   /* D299f/h: $| $~ $^ $% $= $- $: are one token
                                                D365: $\" too */
        bool fusedBar = fusedTxt.size() == 1 && strchr("|~^%=-\":", fusedTxt[0]);
        consume(TK::SCALAR, "$");
        std::string varName;
        if (fusedBar) varName = fusedTxt;
        else if (check(TK::SLASH))     { advance(); varName = "/"; }
        else if (check(TK::NOT))  { advance(); varName = "!"; }
        else if (check(TK::DOT))  { advance(); varName = "."; }
        else if (check(TK::COMMA)){ advance(); varName = ","; }
        else if (check(TK::BACKSLASH)) { advance(); varName = "\\"; }
        else if (check(TK::AND))  { advance(); varName = "&"; }
        else { varName = cur().text; advance(); }
        auto n = std::make_unique<Node>();
        if (varName == "_") {
            /* `local $_` localizes the global $_ (real perl semantics:
               called subs see the localized value). */
            auto lg = std::make_unique<Node>(); lg->kind = NK::LocalGlob;
            lg->name = "_"; lg->line = line;
            if (match(TK::ASSIGN)) lg->left = parseLowNot();
            return parseModifier(std::move(lg), line);
        }
        n->kind = NK::LocalStmt;
        n->name = varName; n->line = line;
        /* D41: local $h{key} / local $arr[idx] */
        if (check(TK::LBRACKET)) {
            advance();
            n->sval = "array_elem";
            n->right = parseExpr();
            consume(TK::RBRACKET, "]");
        } else if (check(TK::LBRACE)) {
            advance();
            n->sval = "hash_elem";
            n->right = parseHashKeySingle();
            consume(TK::RBRACE, "}");
        } else if (check(TK::ARROW)) {
            /* D169: `local $ref->{key} = val;` / `local $ref->[idx] = val;`
               — found via a real perl_dbi_nulls_test.pl script's common
               DBI idiom `local $dbh->{PrintError}=0;`. Single level only
               (the base is the scalar variable just consumed, held in
               n->cond as a ScalarVar expr) — matches the real-world shape;
               a deeper chain (`local $self->{a}{b}`) is not handled. */
            advance(); /* -> */
            auto base = makeScalar(varName, line);
            if (check(TK::LBRACKET)) {
                advance();
                n->sval = "array_elem_deref";
                n->cond = std::move(base);
                n->right = parseExpr();
                consume(TK::RBRACKET, "]");
            } else if (check(TK::LBRACE)) {
                advance();
                n->sval = "hash_elem_deref";
                n->cond = std::move(base);
                n->right = parseHashKeySingle();
                consume(TK::RBRACE, "}");
            }
        }
        /* #11: `local $Carp::CarpLevel += 1` — local makes the value
           undef, then the operator applies: `local $x; $x += 1;`. The
           tokens `; $ NAME` go in front of the operator. */
        {
            TK k = cur().kind;
            bool compound = k == TK::PLUS_ASSIGN || k == TK::MINUS_ASSIGN ||
                            k == TK::STAR_ASSIGN || k == TK::SLASH_ASSIGN ||
                            k == TK::DOT_ASSIGN || k == TK::OR_ASSIGN ||
                            k == TK::AND_ASSIGN || k == TK::DEFINED_OR_ASSIGN ||
                            k == TK::PERCENT_ASSIGN || k == TK::POW_ASSIGN;
            bool plainName = n->sval.empty() && !varName.empty() &&
                             (isalpha((unsigned char)varName[0]) || varName[0] == '_');
            if (compound && plainName) {
                Token semi = cur(); semi.kind = TK::SEMI; semi.text = ";";
                Token sig = cur();  sig.kind = TK::SCALAR; sig.text = "$";
                Token nm = cur();   nm.kind = TK::IDENT; nm.text = varName;
                toks_.insert(toks_.begin() + pos_, {semi, sig, nm});
            }
        }
        if (match(TK::ASSIGN)) {
            /* Chained `local`: `local $SIG{A} = local $SIG{B} = sub {...}`.
               The RHS is itself a `local` statement. Real Perl evaluates it
               (saving/restoring the inner target and assigning the value)
               and yields that assigned value, which the outer local then
               saves/restores under its own target. Emit the inner local as a
               preceding statement (so its save/restore runs) and give the
               outer local a read-back of the inner target as its RHS value,
               both inside a FlatBlock so the inner runs first — matching
               Perl's right-to-left evaluation. The RHS is only a `local` when
               a declarator (`$`/`@`/`%`/`*`/`(`) follows it. */
            TK k1 = peek(1).kind;
            if (check(TK::KW_LOCAL) &&
                (k1 == TK::SCALAR || k1 == TK::ARRAY || k1 == TK::HASH ||
                 k1 == TK::STAR || k1 == TK::LPAREN)) {
                NodePtr inner = parseStmt();
                if (inner && (inner->kind == NK::LocalStmt ||
                              inner->kind == NK::LocalArray ||
                              inner->kind == NK::LocalHash ||
                              inner->kind == NK::LocalGlob)) {
                    NodePtr value = stmtValueExpr(*inner, line);
                    if (value) {
                        n->left = std::move(value);
                        auto fb = std::make_unique<Node>();
                        fb->kind = NK::FlatBlock; fb->line = line;
                        fb->args.push_back(std::move(inner));
                        fb->args.push_back(std::move(n));
                        return parseModifier(std::move(fb), line);
                    }
                }
            }
            n->left = parseLowNot();
        }
        return parseModifier(std::move(n), line);
    }
    if (check(TK::KW_IF))      return parseIf();
    /* desugar: unless(C) B [elsif ...] [else ...] → if(!C) B ... (D151:
       elsif/else after unless used to be a parse error) */
    if (check(TK::KW_UNLESS)) return parseIf();
    if (check(TK::KW_WHILE))   return parseWhile();
    /* LABEL: stmt — loops keep sval=label (last/next/redo); other
       statements wrap as LabelStmt so goto LABEL can find them. */
    if (check(TK::IDENT) && peek(1).kind == TK::COLON) {
        std::string label = cur().text;
        advance(); /* IDENT */
        advance(); /* COLON */
        NodePtr stmt = parseStmt();
        if (!stmt) {
            auto n = std::make_unique<Node>(); n->kind = NK::LabelStmt;
            n->name = label; n->line = line; return n;
        }
        if (stmt->kind == NK::For || stmt->kind == NK::Foreach ||
            stmt->kind == NK::While || stmt->kind == NK::DoWhile) {
            stmt->sval = label;
            return stmt;
        }
        auto n = std::make_unique<Node>(); n->kind = NK::LabelStmt;
        n->name = label; n->body = std::move(stmt); n->line = line;
        return n;
    }
    if (check(TK::KW_GOTO)) {
        advance();
        return parseModifier(parseGotoBody(line), line);
    }
    /* `s{pat}{repl}flags` / `s|pat|repl|flags` — substitution on `$_`.
       The lexer produces a TK::SUBST token for this (including optional
       whitespace between `s` and the delimiter, D200). */
    if (check(TK::SUBST)) {
        std::string txt = cur().text; advance();
        size_t s1 = txt.find('\x01'), s2 = txt.find('\x01', s1 + 1);
        auto n = std::make_unique<Node>(); n->kind = NK::RegexSubst; n->line = line;
        n->sval  = txt.substr(0, s1);                       /* pattern */
        n->name  = txt.substr(s1 + 1, s2 - s1 - 1)         /* replacement */
                 + "\x01" + txt.substr(s2 + 1);             /* flags */
        if (NodePtr interp = interpRegexPattern(n->sval, line, txt.substr(s2 + 1)))
            n->right = std::move(interp);
        /* D235 / opt_strat 18: wrap the bareword s/// in an ExprStmt, just
           like the general expression-statement fallback at line 1061 (and
           like the bareword m// and tr// that fall through it). Leaving it
           as a bare RegexSubst would make the map/grep body emission fall
           through to emitStmt(), which discards the value — so `map {
           s/a/X/r }` yielded nothing while the identical `map { tr///r }`
           worked. Statement-level s/// is unaffected: emitStmt's ExprStmt
           case also just does `freeIfOwned(emitExpr(...))`. */
        auto es = std::make_unique<Node>();
        es->kind = NK::ExprStmt; es->left = std::move(n); es->line = line;
        return parseModifier(std::move(es), line);
    }
    if (check(TK::KW_UNTIL)) {
        advance();
        consume(TK::LPAREN, "(");
        auto cond = makeUnary("!", parseCondExpr(), line);   /* D369 */
        consume(TK::RPAREN, ")");
        auto body = parseBlock();
        auto n = std::make_unique<Node>(); n->kind = NK::While; n->line = line;
        n->cond = std::move(cond); n->body = std::move(body);
        return n;
    }
    if (check(TK::KW_FOR))     return parseFor();
    if (check(TK::KW_FOREACH)) return parseForeach();
    if (check(TK::KW_DO) && pos_ + 1 < toks_.size() && toks_[pos_+1].kind == TK::LBRACE) {
        advance();
        auto blk = parseBlock();
        /* do { } while/until (cond) — post-condition loop. D166: the
           condition doesn't need surrounding parens at all (it's the
           same statement-modifier `while EXPR`/`until EXPR` form
           parseModifier already handles unparenthesized above) — a
           real `do {...} while !(COND);` (found in /usr/bin/perlbug,
           `} while !((($alt) = grep(...)));`) died "expected ( but
           got '!'" because this consumed a literal '(' unconditionally
           instead of just parsing a general expression, which already
           handles an optional leading '(' as ordinary grouping. */
        if (check(TK::KW_WHILE) || check(TK::KW_UNTIL)) {
            bool negate = check(TK::KW_UNTIL);
            advance();
            auto cond = parseCondExpr();   /* D369 */
            match(TK::SEMI);
            if (negate) cond = makeUnary("!", std::move(cond), line);
            auto n = std::make_unique<Node>(); n->kind = NK::DoWhile; n->line = line;
            n->body = std::move(blk); n->cond = std::move(cond);
            return n;
        }
        match(TK::SEMI);
        return blk;
    }
    /* `sub NAME` declares a sub; `sub {` / `sub (` at statement start is an
       anonymous sub expression (a sub's last expression returns it). */
    if (check(TK::KW_SUB) &&
        !(pos_ + 1 < toks_.size() &&
          (toks_[pos_ + 1].kind == TK::LBRACE || toks_[pos_ + 1].kind == TK::LPAREN)))
        return parseSub();
    if (check(TK::KW_PRINT))  { return parseModifier(parsePrint(false), line); }
    if (check(TK::KW_SAY))    { return parseModifier(parsePrint(true),  line); }
    if (check(TK::KW_PRINTF)) {
        advance();
        return parseModifier(parsePrintfBody(line), line);
    }
    if (check(TK::KW_PUSH))   { return parseModifier(parsePush(),        line); }
    if (check(TK::KW_UNSHIFT)){ return parseModifier(parseUnshift(),     line); }
    if (check(TK::KW_RETURN)) { return parseModifier(parseReturn(),      line); }
    if (check(TK::KW_FORMAT)) { return parseModifier(parseFormat(),      line); }
    if (check(TK::KW_WRITE))  { return parseModifier(parseWrite(),       line); }
    if (check(TK::KW_LAST)) {
        advance();
        return parseModifier(parseLastNextRedoBody(NK::Last, line), line);
    }
    if (check(TK::KW_NEXT)) {
        advance();
        return parseModifier(parseLastNextRedoBody(NK::Next, line), line);
    }
    if (check(TK::KW_REDO)) {
        advance();
        return parseModifier(parseLastNextRedoBody(NK::Redo, line), line);
    }
    /* lock(EXPR) — threads::shared scope lock */
    if (check(TK::KW_LOCK)) {
        advance();
        match(TK::LPAREN);
        auto n = std::make_unique<Node>(); n->kind = NK::LockStmt; n->line = line;
        if (check(TK::SCALAR))      { advance(); n->sval = "scalar"; n->name = cur().text; advance(); }
        else if (check(TK::ARRAY))  { advance(); n->sval = "array";  n->name = cur().text; advance(); }
        else if (check(TK::HASH))   { advance(); n->sval = "hash";   n->name = cur().text; advance(); }
        else { n->sval = "scalar"; n->left = parseExpr(); }
        match(TK::RPAREN);
        match(TK::SEMI);
        return n;
    }
      /* cond_wait / cond_signal / cond_broadcast */
    if (check(TK::KW_COND_WAIT) || check(TK::KW_COND_SIGNAL) || check(TK::KW_COND_BROADCAST)) {
        NK kind = check(TK::KW_COND_WAIT) ? NK::CondWait
                : check(TK::KW_COND_SIGNAL) ? NK::CondSignal : NK::CondBcast;
        advance(); match(TK::LPAREN);
        auto n = std::make_unique<Node>(); n->kind = kind; n->line = line;
        n->left = parseExpr();
        match(TK::RPAREN); match(TK::SEMI);
        return n;
    }
    /* tie VAR, CLASS, LIST — also an expression (`my $o = tie $x, ...`).
       The statement form is Pod::Simple::TiedOutFH's `tie *$new, $class, $x`. */
    if (check(TK::KW_TIE)) {
        /* An ExprStmt, so the void-context TIE* object is freed (a leaked
           copy kept the tie object alive past untie: no DESTROY). */
        auto es = std::make_unique<Node>();
        es->kind = NK::ExprStmt; es->left = parseTie(line); es->line = line;
        return parseModifier(std::move(es), line);
    }
    /* untie($var) / untie *$glob — optional parens, postfix modifier
       allowed (`untie *$self if $] >= 5.008`, IO::Compress::Base.pm
       close()). */
    if (check(TK::KW_UNTIE)) {
        advance(); match(TK::LPAREN);
        auto n = std::make_unique<Node>(); n->kind = NK::UntieStmt; n->line = line;
        n->left = parseExpr();
        match(TK::RPAREN); match(TK::SEMI);
        return parseModifier(std::move(n), line);
    }
    if (check(TK::KW_REQUIRE)) {
        return parseModifier(parseRequire(line), line);
    }
    if (check(TK::LBRACE)) {
        /* `{ key => val, ... }` in STATEMENT position (inside a
           map/grep/sort block or any bare block) — when the top level of
           the braces contains a fat comma (or is empty, or starts with a
           bare % sigil) real Perl treats it as an anon-hash-constructor
           EXPRESSION, not a block: `map { {k=>$_} } @list` */
        if (scanBraceHashLike()) {
            int eline = cur().line;
            auto expr = parsePrimary(); /* LBRACE case builds NK::AnonHash */
            auto es = std::make_unique<Node>();
            es->kind = NK::ExprStmt;
            es->left = std::move(expr);
            es->line = eline;
            return parseModifier(std::move(es), eline);
        }
        /* A bare block is a loop that runs once: last/next leave it, redo
           restarts it. Codegen keys on this mark (if/loop bodies are
           Blocks too, and last there targets the enclosing loop). */
        auto blk = parseBlock();
        if (blk && blk->kind == NK::Block && blk->sval.empty()) blk->sval = "bare";
        return blk;
    }
    if (check(TK::KW_DIE) || check(TK::KW_WARN)) {
        bool isDie = check(TK::KW_DIE); advance();
        auto stmt = parseDieWarnBody(isDie, line);
        return parseModifier(std::move(stmt), line);
    }

    /* expression statement. A trailing `=>` / `,` continues as a list
       (`lc($key) => $val` as the last statement of a map block — real
       Pod::Usage.pm). */
    auto expr = parseExpr();
    if (check(TK::FATARROW) || check(TK::COMMA)) {
        NodeList elems;
        elems.push_back(std::move(expr));
        while (match(TK::COMMA) || match(TK::FATARROW)) {
            if (check(TK::RBRACE) || check(TK::SEMI) || check(TK::EOF_TOK) ||
                isModifier())
                break;
            elems.push_back(parseExpr());
        }
        auto lit = std::make_unique<Node>();
        lit->kind = NK::ArrayLit;
        lit->args = std::move(elems);
        lit->line = line;
        expr = std::move(lit);
    }
    auto n = std::make_unique<Node>(); n->kind = NK::ExprStmt; n->left = std::move(expr); n->line = line;
    return parseModifier(std::move(n), line);
}

/* D369: parse a control-flow condition that may be a comma expression
   (`while ($content = &$collector, length $$content)`, LWP/Protocol.pm).
   A comma expression is an ArrayLit in perlc — scalar/boolean context yields
   the LAST element with all elements evaluated (side effects), exactly perl's
   comma-operator semantics. Stops at the condition's terminator: `)` for the
   parenthesized forms, `;`/end-of-statement for the unparenthesized do-while. */
NodePtr Parser::parseCondExpr() {
    int line = cur().line;
    NodePtr e = parseExpr();
    if (!check(TK::COMMA)) return e;
    auto seq = std::make_unique<Node>(); seq->kind = NK::ArrayLit; seq->line = line;
    seq->args.push_back(std::move(e));
    while (match(TK::COMMA)) {
        if (check(TK::RPAREN) || check(TK::SEMI) || check(TK::EOF_TOK) ||
            check(TK::RBRACE) || isModifier()) break;
        seq->args.push_back(parseExpr());
    }
    return seq;
}

/* D370: parse a `goto` target (the KW_GOTO token is already consumed).
   Returns an NK::Goto node; no trailing `;`/modifier is attached (the
   statement-level dispatch appends parseModifier, parsePrimary returns the
   node as-is as an expression). Targets:
     &{EXPR}      a runtime-computed code ref (Compress::Raw::Bzip2's
                  AUTOLOAD `goto &{$AUTOLOAD}`), resolved via
                  perl_call_code_ref.
     &$var/&EXPR  D370: a code ref held in a scalar (or any non-bareword
                  expr) — `goto &$import` (Module/Load.pm's load(), reached
                  via /usr/bin/cpan). Semantically identical to `goto &{$var}`:
                  both deref a code ref. A bareword after `&` is a named sub;
                  a scalar sigil (or other expr) is a code ref.
     &NAME        a named sub (frame replacement: call NAME with current @_).
     LABEL        a lexical goto label.
     EXPR         a computed label (runtime string; not wired, yields undef). */
NodePtr Parser::parseGotoBody(int line) {
    auto n = std::make_unique<Node>(); n->kind = NK::Goto; n->line = line;
    if (check(TK::AND) && pos_ + 1 < toks_.size() &&
        toks_[pos_ + 1].kind == TK::LBRACE) {
        advance(); /* & */
        advance(); /* { */
        auto inner = parseExpr();
        consume(TK::RBRACE, "}");
        n->sval = "coderedir";
        n->left = std::move(inner);
    } else if (check(TK::AND)) {
        advance(); /* & */
        /* D370: `&$var` (and other non-bareword targets) are code refs,
           not named subs — resolve like `goto &{EXPR}` (coderedir). */
        if (check(TK::SCALAR) || check(TK::ARRAY) || check(TK::HASH)) {
            n->sval = "coderedir";
            n->left = parseExpr();
        } else {
            n->sval = "sub";
            n->name = cur().text; advance();
        }
    } else if (check(TK::IDENT) && peek(1).kind != TK::LPAREN) {
        n->sval = "label";
        n->name = cur().text; advance();
    } else {
        n->sval = "expr";
        n->left = parseExpr();
    }
    return n;
}

NodePtr Parser::parseIf() {
    int line = cur().line;
    bool isUnless = check(TK::KW_UNLESS);
    advance(); /* if / unless */
    consume(TK::LPAREN, "(");
    auto cond = parseCondExpr();   /* D369: comma-expression condition */
    consume(TK::RPAREN, ")");
    if (isUnless) cond = makeUnary("!", std::move(cond), line);
    auto body = parseBlock();

    auto n = std::make_unique<Node>(); n->kind = NK::If; n->line = line;
    /* D215: keep the unless mark. Control flow is still `if (!COND)` via
       the unary wrap above; the value of a failed unless is COND itself
       (`unless ("foo") { ... }` yields "foo"), which `!COND` would lose. */
    if (isUnless) n->sval = "unless";
    n->branches.push_back({std::move(cond), std::move(body)});

    while (check(TK::KW_ELSIF)) {
        advance();
        consume(TK::LPAREN, "(");
        auto ec = parseCondExpr();   /* D369 */
        consume(TK::RPAREN, ")");
        auto eb = parseBlock();
        n->branches.push_back({std::move(ec), std::move(eb)});
    }
    if (check(TK::KW_ELSE)) {
        advance();
        auto eb = parseBlock();
        n->branches.push_back({nullptr, std::move(eb)});
    }
    return n;
}

NodePtr Parser::parseWhile() {
    int line = cur().line;
    consume(TK::KW_WHILE);
    consume(TK::LPAREN, "(");
    /* #11: `while () { ... }` loops forever (Benchmark.pm) */
    /* D369: parseCondExpr handles a comma-expression condition (`while
       ($content = &$collector, length $$content)`, LWP/Protocol.pm). */
    auto cond = check(TK::RPAREN) ? makeInt(1, line) : parseCondExpr();
    /* while (<FH>) without explicit assignment → while ($_ = <FH>) */
    if (cond->kind == NK::Readline) {
        auto assign = std::make_unique<Node>(); assign->kind = NK::Assign;
        assign->left  = makeScalar("_", line);
        assign->right = std::move(cond);
        assign->line  = line;
        cond = std::move(assign);
    }
    consume(TK::RPAREN, ")");
    auto body = parseBlock();
    auto n = std::make_unique<Node>(); n->kind = NK::While; n->line = line;
    n->cond = std::move(cond); n->body = std::move(body);
    /* `while (...) BLOCK continue BLOCK` — the continue block runs at
       the loop's continue point (before the condition re-check); `next`
       inside the body lands there. */
    if (check(TK::KW_CONTINUE)) {
        int cline = cur().line;
        advance();
        n->contBlock = parseBlock();
        n->contBlock->line = cline;
    }
    return n;
}

NodePtr Parser::parseFor() {
    int line = cur().line;
    consume(TK::KW_FOR);
    return parseForOrForeachCommon(line);
}

/* Real Perl's `for` and `foreach` are full synonyms, including the
   C-style three-clause form (`foreach ($i=0; $i<10; $i++) { }`) —
   found via two separate real scripts in the same survey,
   /usr/share/doc/ppp/examples/scripts/lcp_rtt_dump and
   /usr/lib/llvm-22/libexec/ccc-analyzer, both spelling the C-style loop
   with `foreach` instead of `for`. Previously only `KW_FOR` ran this
   lookahead-for-a-top-level-`;`-inside-the-parens check; `KW_FOREACH`
   went straight to the list/foreach-variable parse, so a `;` inside
   its parens surfaced as a confusing "expected ) but got ';'". Shared
   here so both keywords get identical treatment. */
NodePtr Parser::parseForOrForeachCommon(int line) {
    /* peek: if next is '(' and body has ';', it's C-style */
    /* otherwise treat as foreach */
    if (check(TK::LPAREN)) {
        /* look ahead for ; inside parens to distinguish C-for from foreach */
        int depth = 0; size_t p = pos_;
        bool hasSemi = false;
        while (p < toks_.size()) {
            if (toks_[p].kind == TK::LPAREN) depth++;
            else if (toks_[p].kind == TK::RPAREN) { depth--; if (depth == 0) break; }
            else if (toks_[p].kind == TK::SEMI && depth == 1) { hasSemi = true; break; }
            p++;
        }
        if (hasSemi) {
            /* C-style: for (init; cond; step) { } */
            consume(TK::LPAREN, "(");
            /* comma-separated items (the C comma operator) are supported in
               both init and step, e.g. for ($i=0,$j=10; ...; $i++,$j--).
               Each item is either a `my`/`our` declaration or a plain expr;
               parseMy() consumes its own trailing ';' when present, so an
               extra match(SEMI) after the loop is always safe (no-op if
               already consumed). Multiple items collect into a FlatBlock,
               which emitStmt() runs in the loop's own scope (no new scope). */
            auto parseForItem = [&]() -> NodePtr {
                if (check(TK::KW_MY) || check(TK::KW_OUR)) return parseMy();
                return parseExpr();
            };
            auto collectCommaSeq = [&](NodePtr first) -> NodePtr {
                if (!check(TK::COMMA)) return first;
                NodeList items;
                items.push_back(std::move(first));
                while (match(TK::COMMA)) items.push_back(parseForItem());
                auto fb = std::make_unique<Node>(); fb->kind = NK::FlatBlock;
                fb->args = std::move(items); fb->line = line;
                return fb;
            };

            NodePtr init;
            if (!check(TK::SEMI)) {
                init = collectCommaSeq(parseForItem());
            }
            match(TK::SEMI);

            NodePtr cond;
            if (!check(TK::SEMI)) { cond = parseExpr(); }
            match(TK::SEMI);

            NodePtr step;
            if (!check(TK::RPAREN)) {
                step = collectCommaSeq(parseExpr());
            }
            consume(TK::RPAREN, ")");
            auto body = parseBlock();

            auto n = std::make_unique<Node>(); n->kind = NK::For; n->line = line;
            n->init = std::move(init); n->cond = std::move(cond);
            n->step = std::move(step); n->body = std::move(body);
            /* `for (...) BLOCK continue BLOCK` */
            if (check(TK::KW_CONTINUE)) {
                int cline = cur().line;
                advance();
                n->contBlock = parseBlock();
                n->contBlock->line = cline;
            }
            return n;
        }
    }

    /* foreach form: for my $x (LIST) { } or for (LIST) { } */
    return parseForeachBody(line);
}

NodePtr Parser::parseForeach() {
    int line = cur().line;
    consume(TK::KW_FOREACH);
    return parseForOrForeachCommon(line);
}

NodePtr Parser::parseForeachBody(int line) {
    /* optional: my $var */
    std::string varName = "_";
    bool globalLoopVar = false;
    if (check(TK::KW_MY)) {
        advance();
        consume(TK::SCALAR, "$");
        varName = cur().text; advance();
    } else if (check(TK::SCALAR)) {
        advance(); /* skip $ */
        varName = cur().text; advance();
        globalLoopVar = true;   /* D299h: `for $n (...)` localizes that variable */
    }

    consume(TK::LPAREN, "(");
    NodeList elems;
    while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
        elems.push_back(parseExpr());
        if (!match(TK::COMMA)) break;
    }
    consume(TK::RPAREN, ")");
    auto body = parseBlock();

    auto n = std::make_unique<Node>(); n->kind = NK::Foreach; n->name = varName; n->line = line;
    if (globalLoopVar) n->ival = 1;
    /* store list in args, body in body */
    n->args = std::move(elems); n->body = std::move(body);
    /* `foreach (LIST) BLOCK continue BLOCK` */
    if (check(TK::KW_CONTINUE)) {
        int cline = cur().line;
        advance();
        n->contBlock = parseBlock();
        n->contBlock->line = cline;
    }
    return n;
}

std::string Parser::parsePrototype() {
    consume(TK::LPAREN, "(");
    std::string p;
    while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
        TK k = cur().kind;
        if (k == TK::SCALAR) p += '$';
        else if (k == TK::ARRAY) p += '@';
        else if (k == TK::HASH || k == TK::PERCENT) p += '%';
        else if (k == TK::AND) p += '&';
        else if (k == TK::STAR) p += '*';
        else if (k == TK::SEMI) p += ';';
        else if (k == TK::PLUS) p += '+';
        else if (k == TK::BACKSLASH) p += '\\';
        else if (k == TK::LBRACKET) p += '[';
        else if (k == TK::RBRACKET) p += ']';
        else if (k == TK::IDENT && cur().text == "_") p += '_';
        /* ignore spaces/other noise inside the prototype */
        advance();
    }
    consume(TK::RPAREN, ")");
    return p;
}

/* D299: `&NAME;` (no parens) calls NAME with the current @_. */
static NodePtr currentArgsNode(int line) {
    auto a = std::make_unique<Node>();
    a->kind = NK::ArrayVar; a->name = "_"; a->line = line;
    return a;
}

void Parser::rememberProto(const std::string &name, const std::string &proto) {
    protoMap_[name] = proto;
    auto sc = name.rfind("::");
    if (sc != std::string::npos)
        protoMap_[name.substr(sc + 2)] = proto;
    else if (currentPackage_ != "main")
        protoMap_[currentPackage_ + "::" + name] = proto;
    else
        protoMap_["main::" + name] = proto;
}

const std::string *Parser::lookupProto(const std::string &name) const {
    auto it = protoMap_.find(name);
    if (it != protoMap_.end()) return &it->second;
    if (const std::string *q = resolveImport(name)) {
        it = protoMap_.find(*q);
        if (it != protoMap_.end()) return &it->second;
    }
    return nullptr;
}

static int protoMinArgs(const std::string &pr) {
    int n = 0;
    for (char c : pr) {
        if (c == ';') break;
        if (c == '@' || c == '%') break;
        if (c == '_') break; /* optional $_ */
        if (c == '$' || c == '&' || c == '*' || c == '+') n++;
    }
    return n;
}

static int protoMaxArgs(const std::string &pr) {
    for (char c : pr)
        if (c == '@' || c == '%') return 1000000;
    int n = 0;
    for (char c : pr)
        if (c == '$' || c == '&' || c == '*' || c == '_' || c == '+') n++;
    return n;
}

void Parser::checkProtoArity(const std::string &name, const std::string &proto,
                             int nargs, int line) {
    int mn = protoMinArgs(proto);
    int mx = protoMaxArgs(proto);
    if (nargs < mn)
        throw std::runtime_error(parseErrPrefix(line) +
            "Not enough arguments for " + name);
    if (nargs > mx)
        throw std::runtime_error(parseErrPrefix(line) +
            "Too many arguments for " + name);
}

NodePtr Parser::parseAnonSubBody(int line, const std::string &proto, NodePtr sigPrefix) {
    consume(TK::LBRACE, "{");
    ++subDepth_;
    NodeList stmts;
    if (sigPrefix) stmts.push_back(std::move(sigPrefix));
    while (!check(TK::RBRACE) && !check(TK::EOF_TOK))
        stmts.push_back(parseStmt());
    --subDepth_;
    consume(TK::RBRACE, "}");
    auto n = std::make_unique<Node>(); n->kind = NK::AnonSub; n->line = line;
    n->name = "__anon_" + std::to_string(++anonCount_);
    n->sval = proto;
    n->body = makeBlock(std::move(stmts), line);
    return n;
}

bool Parser::looksLikeSignature() const {
    /* Called when cur() is LPAREN. Signature if a named sigil param
       ($x / @rest / %h) or, with feature signatures, nameless $. */
    if (pos_ + 1 >= toks_.size()) return false;
    size_t i = pos_ + 1;
    auto k = [&](size_t j) { return j < toks_.size() ? toks_[j].kind : TK::EOF_TOK; };
    if (k(i) == TK::RPAREN) return signaturesEnabled_; /* sub f() */
    /* Scan the parenthesised list. Real Perl forbids two things inside a
       subroutine signature: a top-level `;` (that's a prototype's
       required/optional separator) and adjacent nameless sigils such as
       `$$` or `$@` (each nameless sigil must be followed by an IDENT, or
       by a `,`/`;`/`)`). Either marks a legacy prototype. */
    int depth = 0;
    for (size_t j = i; j < toks_.size(); ++j) {
        TK kj = toks_[j].kind;
        if (kj == TK::RPAREN) break;
        if (kj == TK::LPAREN || kj == TK::LBRACE) { depth++; continue; }
        if ((depth > 0) && (kj == TK::RBRACKET || kj == TK::RBRACE)) { depth--; continue; }
        if (depth != 0) continue;
        if (kj == TK::SEMI) return false;                 /* prototype */
        // Adjacent nameless sigils: illegal in a signature.
        if (kj == TK::SCALAR || kj == TK::ARRAY || kj == TK::HASH) {
            TK nxt = (j + 1 < toks_.size()) ? toks_[j + 1].kind : TK::EOF_TOK;
            if (nxt == TK::SCALAR || nxt == TK::ARRAY || nxt == TK::HASH)
                return false;
        }
    }
    if (k(i) == TK::SCALAR) {
        if (k(i + 1) == TK::IDENT) return true;          /* $x */
        if (signaturesEnabled_) return true;              /* nameless $ */
        return false;                                     /* prototype $ */
    }
    if ((k(i) == TK::ARRAY || k(i) == TK::HASH) && k(i + 1) == TK::IDENT)
        return true;
    return false;
}

NodePtr Parser::parseSignaturePrefix(int line) {
    consume(TK::LPAREN, "(");
    struct P {
        char sigil;          /* $ @ % */
        std::string name;    /* empty = nameless */
        NodePtr def;         /* default expr */
    };
    std::vector<P> ps;
    while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
        P p{};
        p.sigil = '$';
        if (check(TK::SCALAR)) { advance(); p.sigil = '$'; }
        else if (check(TK::ARRAY)) { advance(); p.sigil = '@'; }
        else if (check(TK::HASH)) { advance(); p.sigil = '%'; }
        else { advance(); continue; }
        if (check(TK::IDENT)) { p.name = cur().text; advance(); }
        if (match(TK::ASSIGN)) p.def = parseExpr();
        ps.push_back(std::move(p));
        if (!match(TK::COMMA)) break;
    }
    consume(TK::RPAREN, ")");

    NodeList stmts;
    /* my ($a, $b, @rest) = @_; */
    {
        NodeList lhs;
        for (auto &p : ps) {
            if (p.name.empty()) continue;
            if (p.sigil == '@') {
                auto av = std::make_unique<Node>(); av->kind = NK::ArrayVar;
                av->name = p.name; av->line = line;
                lhs.push_back(std::move(av));
            } else if (p.sigil == '%') {
                auto hv = std::make_unique<Node>(); hv->kind = NK::HashVar;
                hv->name = p.name; hv->line = line;
                lhs.push_back(std::move(hv));
            } else {
                lhs.push_back(makeScalar(p.name, line));
            }
        }
        if (!lhs.empty()) {
            auto rhs = std::make_unique<Node>(); rhs->kind = NK::ArrayVar;
            rhs->name = "_"; rhs->line = line;
            auto list = std::make_unique<Node>(); list->kind = NK::ArrayLit;
            list->args = std::move(lhs); list->line = line;
            auto asg = std::make_unique<Node>(); asg->kind = NK::Assign;
            asg->left = std::move(list); asg->right = std::move(rhs); asg->line = line;
            auto es = std::make_unique<Node>(); es->kind = NK::ExprStmt;
            es->left = std::move(asg); es->line = line;
            /* Declarations: My nodes so codegen allocates slots. */
            NodeList decls;
            for (auto &p : ps) {
                if (p.name.empty()) continue;
                auto d = std::make_unique<Node>(); d->kind = NK::My; d->line = line;
                d->name = std::string(1, p.sigil) + p.name;
                decls.push_back(std::move(d));
            }
            decls.push_back(std::move(es));
            auto fb = std::make_unique<Node>(); fb->kind = NK::FlatBlock;
            fb->args = std::move(decls); fb->line = line;
            stmts.push_back(std::move(fb));
        }
    }
    /* Defaults: $y = expr if @_ < N  (N = 1-based index of this param). */
    for (size_t i = 0; i < ps.size(); i++) {
        if (!ps[i].def || ps[i].name.empty() || ps[i].sigil != '$') continue;
        auto av = std::make_unique<Node>(); av->kind = NK::ArrayVar;
        av->name = "_"; av->line = line;
        auto nlit = makeInt((long long)i + 1, line);
        auto cmp = makeBin("<", std::move(av), std::move(nlit), line);
        auto asg = std::make_unique<Node>(); asg->kind = NK::Assign;
        asg->left = makeScalar(ps[i].name, line);
        asg->right = std::move(ps[i].def); asg->line = line;
        auto es = std::make_unique<Node>(); es->kind = NK::ExprStmt;
        es->left = std::move(asg); es->line = line;
        NodeList body; body.push_back(std::move(es));
        auto iff = std::make_unique<Node>(); iff->kind = NK::If; iff->line = line;
        iff->branches.push_back({std::move(cmp), makeBlock(std::move(body), line)});
        stmts.push_back(std::move(iff));
    }
    auto blk = std::make_unique<Node>(); blk->kind = NK::FlatBlock;
    blk->args = std::move(stmts); blk->line = line;
    return blk;
}

NodePtr Parser::parseAmpBlockCall(std::string name, const std::string &proto, int line) {
    if (const std::string *q = resolveImport(name)) name = *q;
    NodeList args;
    args.push_back(parseAnonSubBody(line, ""));
    match(TK::COMMA);
    /* D201: Perl's ternary `?:` has higher precedence than list operators,
       so `any { ... } LIST ? 1 : 0` parses as `any { ... } LIST_WITH_TERNARY,
       (LAST_ARG ? 1 : 0)`. We detect a trailing `?` after argument parsing
       and fold it into the last argument to match real Perl precedence. */
    while (!check(TK::SEMI) && !check(TK::EOF_TOK) && !isModifier() &&
           !check(TK::RPAREN) && !check(TK::RBRACE) && !check(TK::RBRACKET)) {
        size_t argStart = pos_;
        args.push_back(parseExpr());
        if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
    }
    /* If a `?` follows, fold the ternary into the last argument */
    if (check(TK::QUESTION) && args.size() > 1) {
        /* Parse `? COND : THEN` and append to last arg */
        advance(); /* skip ? */
        NodePtr cond = parseExpr();
        consume(TK::COLON, ":");
        NodePtr thenVal = parseExpr();
        auto tern = std::make_unique<Node>(); tern->kind = NK::BinOp; tern->sval = "?:";
        tern->cond = std::move(cond); tern->left = std::move(thenVal);
        tern->right = nullptr; tern->line = line;
        /* Replace last arg with the ternary */
        args[args.size() - 1] = std::move(tern);
    }
    checkProtoArity(name, proto, (int)args.size(), line);
    auto n = std::make_unique<Node>(); n->kind = NK::Call;
    n->name = name; n->args = std::move(args); n->line = line;
    n->sval = proto;
    n->ival = 0;
    return n;
}

NodePtr Parser::parseSub() {
    int line = cur().line;
    consume(TK::KW_SUB);
    std::string name = cur().text; advance();
    /* qualify with current package when not already qualified and not in main */
    if (name.find("::") == std::string::npos && currentPackage_ != "main")
        name = currentPackage_ + "::" + name;

    std::string proto;
    bool hasProto = false;
    NodePtr sigPrefix;
    if (check(TK::LPAREN)) {
        if (looksLikeSignature()) {
            sigPrefix = parseSignaturePrefix(line);
        } else {
            proto = parsePrototype();
            hasProto = true;
            rememberProto(name, proto);
        }
    }
    /* sub NAME :ATTR(...) :ATTR2 — subroutine attributes. Real Perl
       supports several (:lvalue, :method, :prototype, :locked, :ref,
       :persistent, :warnifunused, ...); only :prototype changes how the
       prototype is seen, and the argumented form :prototype(...)
        carries the prototype itself. We ignore attributes for codegen
       but must consume them — the earlier parser stopped at the first
       attribute and threw "expected { but got ':'". Found via a real
       /usr/bin/bytes.pm: `sub chr :prototype(_) { &CORE::chr }`. */
    while (check(TK::COLON)) {
        advance(); /* : */
        /* attribute name (IDENT, or any leading-alnum bareword) */
        if (check(TK::IDENT) ||
            (!cur().text.empty() &&
             (isalnum((unsigned char)cur().text[0]) || cur().text[0] == '_'))) {
            advance();
        }
        /* argumented form: :name(ARGS) — skip balanced parens */
        if (check(TK::LPAREN)) {
            int d = 1; advance();
            while (d > 0 && !check(TK::EOF_TOK)) {
                if (check(TK::LPAREN)) d++;
                else if (check(TK::RPAREN)) d--;
                advance();
            }
            match(TK::RPAREN);
        }
    }

    /* forward declaration: sub name; or sub name(PROTOTYPE); */
    if (check(TK::SEMI)) {
        advance(); match(TK::RBRACE);
        auto n = std::make_unique<Node>(); n->kind = NK::SubDef;
        n->name = name; n->sval = hasProto ? proto : std::string(); n->line = line;
        return n;
    }
    consume(TK::LBRACE, "{");

    ++subDepth_;
    NodeList stmts;
    if (sigPrefix) stmts.push_back(std::move(sigPrefix));
    while (!check(TK::RBRACE) && !check(TK::EOF_TOK))
        stmts.push_back(parseStmt());
    --subDepth_;
    consume(TK::RBRACE, "}");

    auto n = std::make_unique<Node>(); n->kind = NK::SubDef; n->name = name; n->line = line;
    if (hasProto) n->sval = proto;
    n->body = makeBlock(std::move(stmts), line);
    /* #11: `sub Other::name { }` is compiled in the current package (its
       bare calls and SUPER:: resolve there); recorded when they differ */
    {
        auto sc = name.rfind("::");
        std::string namePkg = sc != std::string::npos ? name.substr(0, sc) : "main";
        if (namePkg != currentPackage_ && !currentPackage_.empty())
            n->init = makeStr(currentPackage_, line);
    }
    return n;
}

NodePtr Parser::parseMy() {
    int line = cur().line;
    bool isOur = check(TK::KW_OUR);
    advance(); /* consume my/our */

    /* my ($a, $b) = ...  or  my (%h) = ...  or  my (@arr) = ... */
    if (check(TK::LPAREN)) {
        advance();

        /* my (%h) = rhs — single hash captures the whole list */
        if (check(TK::HASH) && peek(1).kind == TK::RPAREN) {
            advance();
            std::string nm = cur().text; advance();
            consume(TK::RPAREN, ")");
            NodePtr rhs;
            if (match(TK::ASSIGN)) rhs = parseExpr();
            match(TK::SEMI);
            auto decl = std::make_unique<Node>(); decl->kind = NK::My;
            decl->name = "%" + nm; decl->line = line;
            if (rhs) decl->right = std::move(rhs);
            return decl;
        }

        /* my (@a, @b, ..., $x, ...) — mixed arrays/hashes/scalars */
        /* collect all variable declarations with their sigil types */
        struct VarDecl {
            std::string sigil;  /* "@", "%", "$" */
            std::string name;
        };
        std::vector<VarDecl> allVars;

        if (check(TK::ARRAY)) {
            advance();
            allVars.push_back({"@", cur().text}); advance();
        }
        while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
            if (check(TK::ARRAY)) { advance(); allVars.push_back({"@", cur().text}); advance(); }
            else if (check(TK::HASH)) { advance(); allVars.push_back({"%", cur().text}); advance(); }
            else if (check(TK::SCALAR)) {
                std::string saved = cur().text;
                advance();
                if (saved == "$") { allVars.push_back({"$", cur().text}); advance(); }
                else allVars.push_back({"$", saved});
            }
            /* `my ($a, undef, $b) = LIST` — undef keeps its position */
            else if (check(TK::KW_UNDEF)) { advance(); allVars.push_back({"undef", ""}); }
            else { advance(); continue; }
            if (getenv("PERLC_DBG")) fprintf(stderr, "DBG mylist tok='%s'\n", cur().text.c_str());
            if (!match(TK::COMMA)) break;
        }
        if (getenv("PERLC_DBG")) fprintf(stderr, "DBG mylist exit tok='%s'\n", cur().text.c_str());
        consume(TK::RPAREN, ")");
        /* Sub-task 3: `our ($a, $b) : shared = ...` form.  Parse the
           `: shared` attribute (if present) and apply it to every
           variable in the list.  This mirrors the single-var form
           at line 562. */
        bool listShared = false;
        if (check(TK::COLON) && pos_ + 1 < (int)toks_.size() &&
                toks_[pos_ + 1].text == "shared") {
            advance(); advance();
            listShared = true;
        }
        NodePtr rhs;
        if (match(TK::ASSIGN)) rhs = parseLowNot();
        if (!rhs) rhs = consumeLowOrChain(nullptr);
        bool lowChain = rhs && atLowOrOp();   /* D150: (my (...) = X) or RHS */
        if (!lowChain) match(TK::SEMI);
        /* emit as FlatBlock with multiple decls */
        NodeList stmts;
        for (auto &vd : allVars) {
            if (vd.sigil == "undef") continue;
            auto decl = std::make_unique<Node>(); decl->kind = NK::My;
            decl->name = vd.sigil + vd.name; decl->line = line;
            if (listShared) decl->ival |= 1;  /* shared flag */
            if (isOur) decl->ival |= 2;       /* our → package global */
            stmts.push_back(std::move(decl));
        }
        if (rhs) {
            NodeList lhsList;
            for (auto &vd : allVars) {
                /* Preserve sigil: a trailing @rest/%rest in the LHS list
                   must reach codegen as an ArrayVar/HashVar (not a stripped
                   ScalarVar) so perl_assign's per-index loop can recognize
                   it and slurp the remaining RHS elements instead of trying
                   to bind a same-named scalar that was never declared. */
                if (vd.sigil == "undef") {
                    auto u = std::make_unique<Node>(); u->kind = NK::UndefLit;
                    u->line = line;
                    lhsList.push_back(std::move(u));
                } else if (vd.sigil == "@") {
                    auto av = std::make_unique<Node>(); av->kind = NK::ArrayVar;
                    av->name = vd.name; av->line = line;
                    lhsList.push_back(std::move(av));
                } else if (vd.sigil == "%") {
                    auto hv = std::make_unique<Node>(); hv->kind = NK::HashVar;
                    hv->name = vd.name; hv->line = line;
                    lhsList.push_back(std::move(hv));
                } else {
                    lhsList.push_back(makeScalar(vd.name, line));
                }
            }
            auto lhsArr = std::make_unique<Node>(); lhsArr->kind = NK::ArrayLit;
            lhsArr->args = std::move(lhsList); lhsArr->line = line;
            auto asgn = std::make_unique<Node>(); asgn->kind = NK::Assign;
            asgn->left = std::move(lhsArr); asgn->right = std::move(rhs); asgn->line = line;
            auto es = std::make_unique<Node>(); es->kind = NK::ExprStmt;
            es->left = lowChain ? consumeLowOrChain(std::move(asgn)) : std::move(asgn);
            es->line = line;
            if (lowChain) match(TK::SEMI);
            stmts.push_back(std::move(es));
        }
        auto fb = std::make_unique<Node>(); fb->kind = NK::FlatBlock;
        fb->args = std::move(stmts); fb->line = line;
        return fb;
    }

    /* my $scalar / our $scalar [: shared] [= expr] */
    if (check(TK::SCALAR)) {
        advance(); /* skip $ */
        std::string nm = cur().text; advance();
        auto decl = std::make_unique<Node>(); decl->kind = NK::My;
        decl->name = nm; decl->line = line;
        if (isOur) decl->ival |= 2; /* our → package global */
        if (check(TK::COLON) && pos_ + 1 < (int)toks_.size() &&
                toks_[pos_ + 1].text == "shared") {
            advance(); advance(); /* skip : shared */
            decl->ival |= 1;       /* shared flag */
        }
        if (match(TK::ASSIGN)) {
            decl->right = parseLowNot();
        } else if (isCompoundAssignOp(cur().kind)) {
            /* `my $x <cmp> EXPR` (+=, .=, ||=, //=, &, ...) on a fresh scalar:
               the compound op on undef yields the RHS value, so initializing
               with the RHS matches (a freshly-declared `my $x .= "a"` is "a").
               Handled here the same way as `my $x = EXPR` — compile-only, and
               this is what ptar's `my $usage .= <<'=cut'` needs (the heredoc
               form was previously a hard "unexpected '.='" parse error). */
            advance();
            decl->right = parseLowNot();
            decl->ival |= 4; /* compound-op init on a fresh scalar */
        }
        return finishDeclLowOr(std::move(decl), makeScalar(nm, line), line);
    }

    /* my @arr / our @arr */
    if (check(TK::ARRAY)) {
        advance(); /* skip @ */
        std::string nm = cur().text; advance();
        auto decl = std::make_unique<Node>(); decl->kind = NK::My;
        decl->name = "@" + nm; decl->line = line;
        if (nm == "ISA") decl->sval = currentPackage_; /* tag for codegen */
        if (isOur) decl->ival |= 2; /* our → package global */
        if (check(TK::COLON) && pos_ + 1 < (int)toks_.size() &&
                toks_[pos_ + 1].text == "shared") {
            advance(); advance(); decl->ival |= 1; /* shared flag */
        }
       if (match(TK::ASSIGN)) {
            decl->right = parseLowNot();
        }
        return finishDeclLowOr(std::move(decl), [&]{ auto v = std::make_unique<Node>(); v->kind = NK::ArrayVar; v->name = nm; v->line = line; return v; }(), line);
    }

    /* my %hash / our %hash */
    if (check(TK::HASH)) {
        advance(); /* skip % */
        std::string nm = cur().text; advance();
        auto decl = std::make_unique<Node>(); decl->kind = NK::My;
        decl->name = "%" + nm; decl->line = line;
        if (isOur) decl->ival |= 2; /* our → package global */
        if (check(TK::COLON) && pos_ + 1 < (int)toks_.size() &&
                toks_[pos_ + 1].text == "shared") {
            advance(); advance(); decl->ival |= 1; /* shared flag */
        }
        if (match(TK::ASSIGN)) {
            decl->right = parseLowNot();
        }
        return finishDeclLowOr(std::move(decl), [&]{ auto v = std::make_unique<Node>(); v->kind = NK::HashVar; v->name = nm; v->line = line; return v; }(), line);
    }

     /* fallback: expression statement */
     auto expr = parseExpr();
     /* D191: tolerate a trailing comma after the expression (`$x = f(),`
        before `;`/`}`). */
     consumeTrailingComma();
     match(TK::SEMI);
    auto n = std::make_unique<Node>(); n->kind = NK::ExprStmt; n->left = std::move(expr); n->line = line;
    return n;
}

/* D191: expression-context `my`/`our $x` / `@a` / `%h` [= INIT].
   Name is stored with its sigil, matching the existing expression-`my`
   nodes (emitStmt strips it). Initializer is parseAssign() so
   `our $b = our $c = 7` chains and `or` stays outside the declaration.
   Does not consume `;`. List form `my ($a,$b)` is left to the later
   LPAREN handler — this returns nullptr for that shape. */
NodePtr Parser::parseDeclExpr() {
    /* No inKeyContext_ bail-out here: `$h{my $k = expr}` is a real
       declaration-as-key (see parsePrimary's early dispatch above), and
       the sigil check below already returns nullptr for the bare
       `$h{my}`/`$h{our}` string-key shapes. */
    if (!check(TK::KW_MY) && !check(TK::KW_OUR)) return nullptr;
    TK sig = peek(1).kind;
    if (sig != TK::SCALAR && sig != TK::ARRAY && sig != TK::HASH) return nullptr;
    int line = cur().line;
    bool isOur = check(TK::KW_OUR);
    advance(); /* my / our */
    char sigil = (sig == TK::SCALAR) ? '$' : (sig == TK::ARRAY) ? '@' : '%';
    advance(); /* sigil */
    std::string vname = advance().text;
    auto n = std::make_unique<Node>();
    n->kind = NK::My;
    n->line = line;
    n->name = std::string(1, sigil) + vname;
    if (isOur) n->ival |= 2;
    if (check(TK::COLON) && pos_ + 1 < (int)toks_.size() &&
        toks_[pos_ + 1].text == "shared") {
        advance(); advance();
        n->ival |= 1;
    }
    if (match(TK::ASSIGN)) {
        /* The initializer is a full expression, not a key: real Perl parses
           `$h{my $k = class_to_path $class}`'s RHS as an ordinary
           expression, so a bareword sub call there (`class_to_path $class`,
           Mojo/Home.pm's `$INC{my $file = class_to_path $class}`) must not
           hit the hash-key bareword auto-quote. Clear inKeyContext_ for the
           RHS only — the declaration itself stays in key context so the
           surrounding {key} machinery (comma continuation, `}` stop) is
           unaffected. */
        bool savedKey = inKeyContext_;
        inKeyContext_ = false;
        n->right = parseAssign();
        inKeyContext_ = savedKey;
    }
    return n;
}

NodePtr Parser::parsePrint(bool isSay) {
     int line = cur().line;
     advance(); /* consume print/say */

     /* filehandle detection:
        - bare STDOUT/STDERR ident
        - $fh without a following comma → it's a filehandle, not a value
        - {EXPR} brace-block → it's a filehandle expression */
     std::string fhname;
     auto isBareFhName = [&](const std::string &s) {
         if (s == "STDOUT" || s == "STDERR" || s == "STDIN") return true;
         if (knownBareFH_.count(s)) return true;
         return false;
     };
     if (check(TK::IDENT) && isBareFhName(cur().text)) {
         fhname = cur().text; advance();
      } else if (check(TK::LBRACE)) {
          /* {EXPR} brace-block filehandle form — parse the expression inside braces */
          advance(); /* skip { */
          NodePtr fhExpr = parseExpr();
          consume(TK::RBRACE, "}");
          /* Store the filehandle expression in n->left for codegen to handle */
          auto n = std::make_unique<Node>();
          n->kind = isSay ? NK::SayStmt : NK::PrintStmt;
          n->name = "";
          n->left = std::move(fhExpr);
         /* Now parse the rest as arguments */
          NodeList args;
          while (!check(TK::SEMI) && !check(TK::EOF_TOK) && !isModifier()) {
              if (check(TK::RPAREN)) break; /* for parenthesized form */
              /* D190: a block's last statement needs no `;`, and a trailing
                 comma before `}` is legal (`print {FH} "a", }`). */
              if (check(TK::RBRACE)) break;
              args.push_back(parseLowNot());
              if (!match(TK::COMMA)) break;
          }
         n->args = std::move(args);
         n->line = line;
         return n;
      } else if (check(TK::SCALAR) && peek(1).kind == TK::IDENT) {
         TK t2 = peek(2).kind;
         /* LBRACKET/LBRACE excluded: $arr[i] and $hash{k} are subscripts, not fh.
            KW_ list-producers (map/grep/sort/join/reverse/keys/values/each): real
            Perl's `print $F map {...} (1,2), ...` treats $F as the filehandle;
            including them here lets the parser recognise that association too. */
          bool isFhCtx = (t2 == TK::SCALAR || t2 == TK::ARRAY || t2 == TK::HASH ||
                          t2 == TK::STRING || t2 == TK::INT   || t2 == TK::FLOAT ||
                          t2 == TK::LPAREN
                          || t2 == TK::KW_MAP    || t2 == TK::KW_GREP  || t2 == TK::KW_SORT
                          || t2 == TK::KW_JOIN   || t2 == TK::KW_REVERSE
                          || t2 == TK::KW_KEYS   || t2 == TK::KW_VALUES);
        /* IDENT at t2 only if it's not a string-comparison or x operator */
        if (!isFhCtx && t2 == TK::IDENT) {
            isFhCtx = !isCmpOpWord(peek(2).text);
        }
        if (isFhCtx) {
            pos_++;  /* skip $ */
            fhname = advance().text;  /* variable name */
        }
    }

    NodeList args;
    bool hasParen = match(TK::LPAREN);
    /* print($fh LIST) — scalar filehandle variable in a parenthesized
       print with NO comma: real Perl treats it as the filehandle
       (verified: print($fh "str") writes to $fh, while print($x, "y")
       with a comma prints $x's VALUE followed by "y"). update-xmlcatalog
       writes print( CATALOG_DATA "<x>\n" ) exactly like this. The sigil
       and the name are two tokens ($ then IDENT), so the separator to
       inspect is peek(2). */
    if (hasParen && fhname.empty() && check(TK::SCALAR) &&
        pos_ + 2 < toks_.size() &&
        (toks_[pos_+2].kind == TK::STRING || toks_[pos_+2].kind == TK::INT ||
         toks_[pos_+2].kind == TK::FLOAT || toks_[pos_+2].kind == TK::QWORDS ||
         toks_[pos_+2].kind == TK::BACKTICK) &&
        toks_[pos_+1].kind == TK::IDENT) {
        pos_++; /* skip $ */
        fhname = advance().text;
    }
    /* print( LOG "str" ) — bareword filehandle inside parens (real Perl:
       writes to LOG; a comma there is a real-Perl compile error we don't
       model). Only known/bare-fh names qualify so print( "str", ... )
       stays a plain value list. */
    if (hasParen && fhname.empty() && check(TK::IDENT) &&
        (isBareFhName(cur().text) || cur().text == "STDIN" ||
         cur().text == "STDOUT" || cur().text == "STDERR")) {
        fhname = cur().text; advance();
    }
    /* D155: `print WORD;` / `print WORD g()` — WORD is a filehandle unless
       it names a sub (perl). Only codegen knows the callable set, so build a
       bareword call and let the D153 probe (emitBareFhPrintProbe) decide.
       Imports, constants and known handles are resolved here as before. */
    if (!hasParen && fhname.empty() && check(TK::IDENT) &&
        !resolveImport(cur().text) && !constMap_.count(cur().text) &&
        !knownBareFH_.count(cur().text) && !isCmpOpWord(cur().text) &&
        cur().text.find("::") == std::string::npos) {
        TK k1 = peek(1).kind;
        bool endsStmt = (k1 == TK::SEMI || k1 == TK::EOF_TOK || k1 == TK::RBRACE ||
                         k1 == TK::KW_IF || k1 == TK::KW_UNLESS || k1 == TK::KW_WHILE ||
                         k1 == TK::KW_UNTIL || k1 == TK::KW_FOR || k1 == TK::KW_FOREACH ||
                         k1 == TK::KW_OR || k1 == TK::KW_AND);
        if (endsStmt) {
            auto c = std::make_unique<Node>(); c->kind = NK::Call;
            c->name = cur().text; c->line = line; c->ival = 1;
            c->fval = 1.0;   /* D155: zero-arg print-filehandle candidate */
            advance();
            args.push_back(std::move(c));
        } else if (k1 == TK::IDENT && !isCmpOpWord(peek(1).text) &&
                   peek(2).kind != TK::FATARROW) {
            std::string nm = cur().text; advance();
            args.push_back(parseBareCall(nm, line));
            while (match(TK::COMMA)) {
                if (check(TK::SEMI) || check(TK::EOF_TOK) || isModifier()) break;
                if (check(TK::RBRACE)) break; /* D190 */
                args.push_back(parseLowNot());
            }
        }
    }
    while (!check(TK::SEMI) && !check(TK::EOF_TOK) && !isModifier()) {
        if (hasParen && check(TK::RPAREN)) break;
        if (!hasParen && check(TK::RBRACE)) break; /* D190 */
        args.push_back(parseLowNot());
        if (!match(TK::COMMA)) break;
        /* D191: a trailing comma before `}`/`)` (the last argument of a
           print/say with no following element) is legal Perl — stop here
           rather than trying to parse the delimiter as another argument,
           the same guard `parsePush`/`parseUnshift` apply. */
        if (atTrailingDelim()) break;
    }
    if (hasParen) match(TK::RPAREN);

    auto n = std::make_unique<Node>();
    n->kind = isSay ? NK::SayStmt : NK::PrintStmt;
    n->name = fhname;
    n->args = std::move(args); n->line = line;
    return n;
}

/* D234: require Module::Name / "file.pm" / VERSION / EXPR.
   Does not consume a trailing semicolon. EXPR uses named-unary
   precedence (concat and =~ are inside the operand; a comparison or
   comma is not). name "expr" distinguishes a runtime filename from
   the empty-sval VERSION no-op. */
NodePtr Parser::parseRequire(int line) {
    advance(); /* require */
    std::string modname;
    /* require v5.8.1 lexes as IDENT "v5" DOT INT "8" DOT INT "1". */
    if (check(TK::IDENT) && cur().text.size() >= 2 &&
        cur().text[0] == 'v' && isdigit((unsigned char)cur().text[1])) {
        advance();
        while (match(TK::DOT) && (check(TK::INT) || check(TK::FLOAT))) advance();
        auto n = std::make_unique<Node>(); n->kind = NK::RequireStmt;
        n->sval = ""; n->line = line;
        return n;
    }
    if (check(TK::IDENT)) { modname = cur().text; advance(); }
    else if (check(TK::STRING)) { modname = cur().text; advance(); }
    else if (check(TK::FLOAT) || check(TK::INT)) {
        advance();
        auto n = std::make_unique<Node>(); n->kind = NK::RequireStmt;
        n->sval = ""; n->line = line;
        return n;
    } else {
        auto n = std::make_unique<Node>(); n->kind = NK::RequireStmt;
        n->line = line; n->name = "expr";
        if (match(TK::LPAREN)) {
            n->left = parseExpr();
            consume(TK::RPAREN, ")");
        } else {
            n->left = parseNamedUnaryArg(false, line);
        }
        return n;
    }
    auto n = std::make_unique<Node>(); n->kind = NK::RequireStmt;
    n->sval = modname; n->line = line;
    return n;
}

NodePtr Parser::parsePush() {
    int line = cur().line;
    consume(TK::KW_PUSH);
    bool hasParen = match(TK::LPAREN);
    consume(TK::ARRAY, "@");
    NodeList vals;
    NodePtr refExpr;
    std::string arrName;
    /* push @{EXPR}, val  or  push @$ref, val  or  push @arr, val */
    if (check(TK::LBRACE)) {
        advance(); /* skip { */
        refExpr = parseExpr();
        consume(TK::RBRACE, "}");
    } else if (check(TK::SCALAR)) {
        advance(); /* skip $ */
        std::string nm = cur().text; advance();
        refExpr = makeScalar(nm, line);
    } else {
        arrName = cur().text; advance();
    }
    if (!match(TK::COMMA)) match(TK::FATARROW);   /* #11: `push @argv => <STDIN>` */
    /* D190: `push @x, sprintf(...), }` — the comma is consumed, then `}`
       ends the block. Real Perl accepts a trailing comma as the last
       statement of a block (no semicolon required). Do not treat `}` as
       the end when the call itself is parenthesized (`push(@a, {k=>1})`
       — that `}` belongs to the hash, and is consumed inside parseLowNot). */
    while (!check(TK::SEMI) && !check(TK::EOF_TOK) && !isModifier()) {
        if (hasParen && check(TK::RPAREN)) break;
        if (!hasParen && check(TK::RBRACE)) break;
        vals.push_back(parseLowNot());
        /* D233: `push (@args, alt => 1)` — `=>` is a comma, same as join. */
        if (!(match(TK::COMMA) || match(TK::FATARROW))) break;
        /* D191: a trailing comma before `}`/`)`/`]` (the last argument of a
           list with no following element) is legal Perl — stop here rather
           than trying to parse the delimiter as another element. */
        if (atTrailingDelim()) break;
    }
    if (hasParen) match(TK::RPAREN);
    auto n = std::make_unique<Node>(); n->kind = NK::PushStmt;
    n->name = arrName; n->args = std::move(vals); n->line = line;
    if (refExpr) n->left = std::move(refExpr); /* @$ref or @{EXPR} form */
    return n;
}

NodePtr Parser::parseUnshift() {
    int line = cur().line;
    consume(TK::KW_UNSHIFT);
    bool hasParen = match(TK::LPAREN);
    consume(TK::ARRAY, "@");
    NodePtr refExpr;
    std::string arrName;
    if (check(TK::LBRACE)) {           /* @{expr} — deref arbitrary expression */
        advance();
        refExpr = parseExpr();
        consume(TK::RBRACE, "}");
    } else if (check(TK::SCALAR)) {    /* @$ref — scalar deref */
        advance();
        std::string nm = cur().text; advance();
        refExpr = makeScalar(nm, line);
    } else {
        arrName = cur().text; advance();
    }
    if (!match(TK::COMMA)) match(TK::FATARROW);   /* #11 */
    NodeList vals;
    while (!check(TK::SEMI) && !check(TK::EOF_TOK) && !isModifier()) {
        if (hasParen && check(TK::RPAREN)) break;
        if (!hasParen && check(TK::RBRACE)) break; /* D190 */
        vals.push_back(parseLowNot());
        /* D233: `unshift` takes the same `=>`-as-comma list as push. */
        if (!(match(TK::COMMA) || match(TK::FATARROW))) break;
        /* D191: trailing comma before `}`/`)`/`]` (see parsePush). */
        if (atTrailingDelim()) break;
    }
    if (hasParen) match(TK::RPAREN);
    auto n = std::make_unique<Node>(); n->kind = NK::UnshiftStmt2;
    n->name = arrName; n->args = std::move(vals); n->line = line;
    if (refExpr) n->left = std::move(refExpr);
    return n;
}

/* D225: printf's arguments, after the keyword. Shared by the statement
   form, `and printf`, and `return printf STDERR "..."`. */
NodePtr Parser::parsePrintfBody(int line) {
    std::string fhname;
    NodePtr fhExpr;
    /* D257: `printf {$fh} FMT, LIST` — same brace filehandle as print.
       Pod::Simple and the tie tests write through a gensym this way.
       The expression lives in n->right; the format stays in n->left. */
    if (check(TK::LBRACE)) {
        advance();
        fhExpr = parseExpr();
        consume(TK::RBRACE, "}");
    } else if (check(TK::IDENT) &&
        (cur().text == "STDOUT" || cur().text == "STDERR" || cur().text == "STDIN" ||
         knownBareFH_.count(cur().text))) {
        fhname = cur().text; advance();
    } else if (check(TK::SCALAR) && peek(1).kind == TK::IDENT) {
        TK t2 = peek(2).kind;
        bool isFhCtx = (t2 == TK::SCALAR || t2 == TK::ARRAY || t2 == TK::HASH ||
                         t2 == TK::STRING || t2 == TK::INT   || t2 == TK::FLOAT ||
                         t2 == TK::LPAREN
                        || t2 == TK::KW_MAP    || t2 == TK::KW_GREP   || t2 == TK::KW_SORT
                        || t2 == TK::KW_JOIN   || t2 == TK::KW_REVERSE
                        || t2 == TK::KW_KEYS   || t2 == TK::KW_VALUES);
        if (!isFhCtx && t2 == TK::IDENT) {
            isFhCtx = !isCmpOpWord(peek(2).text);
        }
        if (isFhCtx) { pos_++; fhname = advance().text; }
    }
    bool hasParen = check(TK::LPAREN);
    if (hasParen) advance();
    /* D153: printf(FH "fmt", ...) — a bareword directly followed by a
       term (no comma) inside the parens is the filehandle. */
    if (hasParen && fhname.empty() && check(TK::IDENT) &&
        (peek(1).kind == TK::STRING || peek(1).kind == TK::SCALAR)) {
        fhname = cur().text; advance();
    }
    NodePtr fmt = parseLowNot();
    NodeList args;
    while (match(TK::COMMA) || match(TK::FATARROW)) {
        if (check(TK::RPAREN)) break;
        if (!hasParen && isModifier()) break;
        if (check(TK::SEMI) || check(TK::EOF_TOK)) break;
        if (!hasParen && check(TK::RBRACE)) break;
        args.push_back(parseLowNot());
    }
    if (hasParen) consume(TK::RPAREN, ")");
    auto n = std::make_unique<Node>(); n->kind = NK::PrintfStmt; n->line = line;
    n->name = fhname; n->left = std::move(fmt); n->args = std::move(args);
    if (fhExpr) n->right = std::move(fhExpr);
    return n;
}

NodePtr Parser::parseReturn() {
    int line = cur().line;
    consume(TK::KW_RETURN);
    NodePtr val;
    /* D155: bare `return` before `}` / `)` (`f() or return }`) */
    if (!check(TK::SEMI) && !isModifier() && !check(TK::RBRACE) &&
        !check(TK::RPAREN) && !check(TK::EOF_TOK) && !check(TK::COLON)) {
        /* D225: `return printf STDERR "fmt", args` — printf is a term here. */
        if (check(TK::KW_PRINTF)) {
            int pline = cur().line;
            advance();
            val = parsePrintfBody(pline);
        } else
        val = parseLowNot();
        /* Unparenthesized multi-value return (`return '', '', 0`):
           collect all comma-separated values into an ArrayLit so the
           return produces a list, not just the first element. */
        if (check(TK::COMMA)) {
            NodeList elems;
            elems.push_back(std::move(val));
            while (match(TK::COMMA)) {
                if (check(TK::SEMI) || isModifier() || check(TK::RBRACE) ||
                    check(TK::RPAREN) || check(TK::EOF_TOK) || check(TK::COLON))
                    break;
                elems.push_back(parseLowNot());
            }
            auto arr = std::make_unique<Node>(); arr->kind = NK::ArrayLit;
            arr->args = std::move(elems); arr->line = line;
            val = std::move(arr);
        }
    }
    auto n = std::make_unique<Node>(); n->kind = NK::Return; n->line = line;
    n->left = std::move(val);
    return n;
}

/* parseDieWarnBody / parseLastNextRedoBody — split-out bodies for the
   `die`/`warn`/`last`/`next` statement-keyword parsers.  These DO NOT
   call parseModifier (so they leave the `;` to the caller) and DO NOT
   consume the leading keyword.  Used by `parseOrRhs` to parse the
   rhs of `expr or die ...` without the double-parseModifier pitfall
   that arises from invoking the full `parseStmt` recursively. */
NodePtr Parser::parseDieWarnBody(bool isDie, int line) {
    NodePtr msg;
    if (!check(TK::SEMI) && !isModifier() && !check(TK::EOF_TOK) && !check(TK::RBRACE)) {
        msg = parseLowNot();
        /* D178: die/warn LIST — a comma-separated multi-argument form
           with no parens (`warn "a\n", "b\n", "c\n";`) — found via a
           real /usr/bin/geteltorito script. Real Perl joins every
           list element with NO separator (exactly like a multi-arg
           print), not just the last one. Rather than wrapping the
           extra args in an NK::ArrayLit (whose scalar-context
           emitExpr already means "evaluate each, keep only the
           last" — wrong semantics here), build a left-associative
           string-concatenation chain (`.`) directly: the existing
           `.` operator's codegen already stringifies and joins
           operands correctly, with zero other changes needed. */
        while (check(TK::COMMA)) {
            advance();
            if (check(TK::SEMI) || isModifier() || check(TK::EOF_TOK) || check(TK::RBRACE))
                break;
            msg = makeBin(".", std::move(msg), parseLowNot(), line);
        }
    }
    auto n = std::make_unique<Node>();
    n->kind = isDie ? NK::DieStmt : NK::WarnStmt; n->line = line;
    n->left = std::move(msg);
    return n;
}

NodePtr Parser::parseLastNextRedoBody(NK kind, int line) {
    auto n = std::make_unique<Node>(); n->kind = kind; n->line = line;
    if (kind == NK::Last || kind == NK::Next) {
        if (check(TK::IDENT)) { n->sval = cur().text; advance(); } /* optional label */
    }
    return n;
}

/* ── statement modifiers ─────────────────────────────────────────────────── */

bool Parser::isModifier() const {
    TK k = toks_[pos_].kind;
    return k == TK::KW_IF || k == TK::KW_UNLESS ||
           k == TK::KW_WHILE || k == TK::KW_UNTIL ||
           k == TK::KW_FOR   || k == TK::KW_FOREACH;
}

/* Consume a low-precedence or/and/xor chain (statement separators in
   Perl).  Used after my/local/state declarations where the initializer
   is parsed with parseLowNot() which stops before or/and/xor. */
/* Consume a low-precedence or/and/xor chain after a declaration's
   initializer. Historically the chain was parsed and DISCARDED (no-op
   semantics); but when the RHS is a control-flow keyword
   (`my $n = EXPR || next;` — pl2pm), discarding it changes program
   behavior, so the chain is now returned as a real BinOp node (nullptr
   when there was nothing). Callers fold it onto the declared RHS. */
 bool Parser::atLowOrOp() {
     return check(TK::KW_OR) || check(TK::KW_AND) ||
            (cur().kind == TK::IDENT && cur().text == "xor");
 }

 /* D191: true when cur() is a closing delimiter (`}`, `)` or `]`) that can
    never begin a new list element — so a comma just before it is a trailing
    comma (real Perl: the final comma of a list is optional and may be left
    off with the element). Used both to stop an arg-list loop from trying to
    parse the delimiter as another element and to recognize a statement's
    trailing comma in the block loop. */
 bool Parser::atTrailingDelim() {
     TK k = cur().kind;
     return k == TK::RBRACE || k == TK::RPAREN || k == TK::RBRACKET;
 }

 /* D191: consume a trailing comma if cur() is a COMMA and the token that
    follows terminates the enclosing scope/statement (`;`/`}`/`)`/`]`/a
    statement modifier, or EOF). Real Perl lets the final comma of a
    list/statement stand with no following element; without this the comma
    is left dangling and the next parseStmt chokes on it. Returns true if a
    comma was consumed. */
  bool Parser::consumeTrailingComma() {
      if (!check(TK::COMMA)) return false;
      if (pos_ + 1 >= toks_.size()) { advance(); return true; }  /* comma before EOF */
      TK nk = toks_[pos_ + 1].kind;
      if (nk == TK::SEMI || nk == TK::RBRACE || nk == TK::RPAREN ||
             nk == TK::RBRACKET || nk == TK::EOF_TOK || isModifier()) {
          advance(); /* consume the trailing comma */
          return true;
      }
      return false;
  }

/* D150: `my $x = INIT or RHS` is `(my $x = INIT) or RHS` — the declaration's
   assignment, not INIT alone, is the LHS (folding RHS into INIT put a list
   initializer in scalar context: `my @r = reverse 1, 2 or ...` gave ("21")).
   Split into `my $x; ($x = INIT) or RHS` in a scope-less FlatBlock. */
NodePtr Parser::finishDeclLowOr(NodePtr decl, NodePtr var, int line) {
    if (!decl->right || !atLowOrOp()) {
        decl->right = consumeLowOrChain(std::move(decl->right));
        /* D191: tolerate a trailing comma after the RHS (e.g. `my $x = 5,`
           or `my $v = pop @a,` before `;`/`}`). */
        consumeTrailingComma();
        /* #11: the comma operator after a declaration —
           `my $end = $p->end_time, my $test = $self->test($n);` */
        if (check(TK::COMMA)) {
            auto fb = std::make_unique<Node>();
            fb->kind = NK::FlatBlock; fb->line = line;
            fb->args.push_back(std::move(decl));
            while (match(TK::COMMA)) {
                if (check(TK::SEMI) || check(TK::EOF_TOK) || check(TK::RBRACE) || isModifier()) break;
                auto es = std::make_unique<Node>();
                es->kind = NK::ExprStmt; es->line = line;
                es->left = parseLowNot();
                fb->args.push_back(std::move(es));
            }
            match(TK::SEMI);
            return fb;
        }
        /* D224: `our $NL = $/ unless defined $NL` — the declaration is
           in scope for the whole block; only the initializer is
           conditional. A bare `my $x if $c` still declares, and the
           modifier is consumed as a discarded expression. */
        if (isModifier()) {
            NodePtr init = std::move(decl->right);
            auto fb = std::make_unique<Node>();
            fb->kind = NK::FlatBlock; fb->line = line;
            fb->args.push_back(std::move(decl));
            auto es = std::make_unique<Node>();
            es->kind = NK::ExprStmt; es->line = line;
            if (init) {
                auto asgn = std::make_unique<Node>();
                asgn->kind = NK::Assign; asgn->line = line;
                asgn->left = std::move(var);
                asgn->right = std::move(init);
                es->left = std::move(asgn);
            } else {
                es->left = makeInt(0, line);
            }
            fb->args.push_back(parseModifier(std::move(es), line));
            return fb;
        }
        return parseModifier(std::move(decl), line);
    }
    auto asgn = std::make_unique<Node>(); asgn->kind = NK::Assign; asgn->line = line;
    asgn->left = std::move(var); asgn->right = std::move(decl->right);
    auto es = std::make_unique<Node>(); es->kind = NK::ExprStmt; es->line = line;
    es->left = consumeLowOrChain(std::move(asgn));
    /* D191: tolerate a trailing comma after the RHS. */
    consumeTrailingComma();
    auto fb = std::make_unique<Node>(); fb->kind = NK::FlatBlock; fb->line = line;
    fb->args.push_back(std::move(decl));
    fb->args.push_back(std::move(es));
    return parseModifier(std::move(fb), line);
}

NodePtr Parser::consumeLowOrChain(NodePtr init) {
    NodePtr acc = std::move(init);
    while (check(TK::KW_OR) || check(TK::KW_AND) ||
           (cur().kind == TK::IDENT && cur().text == "xor")) {
        int line = cur().line;
        bool isXor = check(TK::IDENT);
        std::string op = check(TK::KW_AND) ? "&&" : "||";
        advance();
        NodePtr rhs = parseOrRhs();
        if (!acc)       acc = std::move(rhs);
        else if (isXor) acc = makeLogicalXor(std::move(acc), std::move(rhs), line);
        else            acc = makeBin(op, std::move(acc), std::move(rhs), line);
    }
    return acc;
}

/* Wrap stmt in an if/while/foreach node if a modifier keyword follows.
   Always consumes the trailing semicolon. */
/* D150: the value a statement node evaluates to when used as the LHS of a
   low-precedence or/and/xor, or nullptr when the statement never completes
   normally (return/last/next/redo/goto/die), whose RHS is unreachable. */
NodePtr Parser::stmtValueExpr(Node &stmt, int line) {
    auto scalarOfArray = [&](const std::string &name, const Node *ref) {
        auto sc = std::make_unique<Node>(); sc->kind = NK::ScalarFunc; sc->line = line;
        if (ref) {
            auto d = std::make_unique<Node>(); d->kind = NK::DerefArray;
            d->left = ref->clone(); d->line = line;
            sc->left = std::move(d);
        } else {
            sc->name = name;
        }
        return sc;
    };
    switch (stmt.kind) {
    case NK::PrintStmt: case NK::SayStmt: case NK::PrintfStmt:
    case NK::WarnStmt:  case NK::RequireStmt:
        return makeInt(1, line);           /* perlc's print/warn never fail */
    case NK::StateDecl:
        /* `state @a`/`state %h` in a low-or/and chain value position:
           array → element count, hash → key count (the scalar-context
           values of the containers), mirroring LocalArray/LocalHash. */
        if (!stmt.name.empty() && stmt.name[0] == '@')
            return scalarOfArray(stmt.name.substr(1), nullptr);
        if (!stmt.name.empty() && stmt.name[0] == '%') {
            auto k = std::make_unique<Node>(); k->kind = NK::KeysFunc;
            k->name = stmt.name.substr(1); k->line = line;
            return k;
        }
        return makeScalar(stmt.name, line);
    case NK::LocalGlob:
        if (stmt.name == "_") return makeScalar("_", line);
        return makeInt(1, line);
    case NK::LocalStmt: {
        if (stmt.sval.empty()) return makeScalar(stmt.name, line);
        if (!stmt.right) return nullptr;
        auto e = std::make_unique<Node>();
        e->kind = (stmt.sval == "hash_elem") ? NK::HashElem : NK::ArrayElem;
        e->name = stmt.name; e->left = stmt.right->clone(); e->line = line;
        return e;
    }
    case NK::LocalArray:
        return scalarOfArray(stmt.name, nullptr);
    case NK::LocalHash: {
        auto k = std::make_unique<Node>(); k->kind = NK::KeysFunc;
        k->name = stmt.name; k->line = line;
        return k;
    }
    case NK::PushStmt: case NK::UnshiftStmt2:
        return scalarOfArray(stmt.name, stmt.left.get());
    case NK::ExprStmt:
        if (stmt.left) return stmt.left->clone();
        return nullptr;
    default:
        return nullptr;
    }
}

NodePtr Parser::parseModifier(NodePtr stmt, int line) {
    if (check(TK::KW_IF) || check(TK::KW_UNLESS)) {
        bool neg = check(TK::KW_UNLESS); advance();
        /* Don't treat a leading '(' as wrapping the whole condition —
           `last if (-e $_) && $x` groups only the filetest. parseExpr
           already handles parenthesised subexpressions. */
        auto cond = parseExpr();
        if (neg) cond = makeUnary("!", std::move(cond), line);
        /* #11: a statement modifier is not a scope: `local X = V if C`
           lasts to the end of the enclosing block, so a local's body is an
           unscoped FlatBlock, not a Block (which restores on exit). */
        NK sk = stmt ? stmt->kind : NK::Block;
        bool isLocal = sk == NK::LocalStmt || sk == NK::LocalArray ||
                       sk == NK::LocalHash || sk == NK::LocalGlob ||
                       sk == NK::LocalHashSlice;
        NodeList body; body.push_back(std::move(stmt));
        auto n = std::make_unique<Node>(); n->kind = NK::If; n->line = line;
        if (neg) n->sval = "unless"; /* D215: see parseIf */
        NodePtr bodyBlock;
        if (isLocal) {
            bodyBlock = std::make_unique<Node>(); bodyBlock->kind = NK::FlatBlock;
            bodyBlock->args = std::move(body); bodyBlock->line = line;
        } else bodyBlock = makeBlock(std::move(body), line);
        n->branches.push_back({std::move(cond), std::move(bodyBlock)});
        match(TK::SEMI);
        return n;
    }
    if (check(TK::KW_WHILE) || check(TK::KW_UNTIL)) {
        bool neg = check(TK::KW_UNTIL); advance();
        auto cond = parseExpr();
        /* D299f: `STMT while <FH>` assigns $_ like `while (<FH>)` */
        if (!neg && cond->kind == NK::Readline) {
            auto assign = std::make_unique<Node>(); assign->kind = NK::Assign;
            assign->left  = makeScalar("_", line);
            assign->right = std::move(cond);
            assign->line  = line;
            cond = std::move(assign);
        }
        if (neg) cond = makeUnary("!", std::move(cond), line);
        NodeList body; body.push_back(std::move(stmt));
        auto n = std::make_unique<Node>(); n->kind = NK::While; n->line = line;
        n->name = "modifier";   /* D299f: perl voids it with the enclosing unit (sval is a label) */
        n->cond = std::move(cond); n->body = makeBlock(std::move(body), line);
        match(TK::SEMI);
        return n;
    }
    if (check(TK::KW_FOR) || check(TK::KW_FOREACH)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        NodeList elems;
        while (!check(TK::SEMI) && !check(TK::EOF_TOK)) {
            if (hasParen && check(TK::RPAREN)) break;
            if (!hasParen && check(TK::RBRACE)) break; /* D190 */
            elems.push_back(parseExpr());
            if (!match(TK::COMMA)) break;
        }
        if (hasParen) match(TK::RPAREN);
        NodeList body; body.push_back(std::move(stmt));
        auto n = std::make_unique<Node>(); n->kind = NK::Foreach; n->line = line;
        n->name = "_"; n->args = std::move(elems);
        n->body = makeBlock(std::move(body), line);
        match(TK::SEMI);
        return n;
    }
    /* `STMT or/and/xor RHS` (D147/D150). The statement's own arguments stop
       at the low-precedence operator (list-operator precedence), so STMT is
       the LHS. Rebuild it as `STMT; VALUE op RHS` in a scope-less FlatBlock
       (a real block would end `local`'s dynamic scope and re-scope `state`),
       where VALUE is what the statement evaluates to in perl — see
       stmtValueExpr(). Statements that never complete normally (return,
       last/next/redo, goto, die) have no value: their RHS is unreachable in
       real Perl too, so it is parsed and dropped. */
    if (check(TK::KW_OR) || check(TK::KW_AND) ||
        (cur().kind == TK::IDENT && cur().text == "xor")) {
        NodePtr value = stmtValueExpr(*stmt, line);
        if (value) {
            auto es = std::make_unique<Node>(); es->kind = NK::ExprStmt; es->line = line;
            es->left = consumeLowOrChain(std::move(value));
            auto fb = std::make_unique<Node>(); fb->kind = NK::FlatBlock; fb->line = line;
            fb->args.push_back(std::move(stmt));
            fb->args.push_back(std::move(es));
            return parseModifier(std::move(fb), line);
        }
        while (check(TK::KW_OR) || check(TK::KW_AND) ||
               (cur().kind == TK::IDENT && cur().text == "xor")) {
            advance();            /* consume or/and/xor */
            parseOrRhs();         /* consume (unreachable) RHS */
        }
        return parseModifier(std::move(stmt), line);  /* `next or X if C` */
    }
    /* D191: tolerate a trailing comma after the statement (`push @a,` or
       `my $x = 5,` before `;`/`}`). */
    consumeTrailingComma();
    if (!match(TK::SEMI) && !check(TK::RBRACE) && !check(TK::EOF_TOK)) noSemi_ = true;
    return stmt;
}

/* ── expressions ─────────────────────────────────────────────────────────── */

NodePtr Parser::parseExpr()    { return parseLowOr(); }

/* D150: one argument of a list operator (print, push, map, sort, a bareword
   call, ...). Without parentheses a list operator's arguments stop at the
   low-precedence and/or/xor (`push @a, 1 or die` is `(push @a, 1) or die`);
   inside parentheses the full expression grammar applies. */
NodePtr Parser::parseListOpArg(bool parens) { return parens ? parseExpr() : parseLowNot(); }

/* D155: the operand of a named unary operator (length, lc/uc/lcfirst/
   ucfirst, chr/ord/hex/oct, abs/int/sqrt). With no operand (`map { ord }`,
   `length;`, `lc,`) it is $_. Without parens the operand binds tighter
   than comparison and logical operators but looser than arithmetic/concat:
   `length $x > 3` is length($x) > 3, `uc $a . $b` is uc($a . $b) — it was
   parsed with the full expression grammar, so `length $x > 3` computed
   length($x > 3). */
NodePtr Parser::parseNamedUnaryArg(bool parens, int line) {
    TK k = cur().kind;
    bool none = (k == TK::RPAREN || k == TK::RBRACE || k == TK::RBRACKET ||
                 k == TK::SEMI || k == TK::COMMA || k == TK::FATARROW ||
                 k == TK::EOF_TOK || k == TK::QUESTION || k == TK::COLON ||
                 k == TK::KW_OR || k == TK::KW_AND || k == TK::AND || k == TK::OR ||
                 k == TK::OR2 || k == TK::AND2 || k == TK::DEFINED_OR || k == TK::EQ || k == TK::NE ||
                 k == TK::LT || k == TK::GT || k == TK::LE || k == TK::GE ||
                 k == TK::SPACESHIP || (k == TK::IDENT && isCmpOpWord(cur().text)) ||
                 isModifier());
    if (none) return makeScalar("_", line);
    /* D236: =~ binds tighter than + . * <<, so the operand is parseShift
       (the outermost arithmetic level), not parseBinding. `uc $a . $b`
       stays uc($a . $b); `length $x > 3` stays (length $x) > 3. */
    return parens ? parseExpr() : parseShift();
}

/* D152: the filehandle argument of close/eof/tell/binmode/fileno. A bareword
   there is always a filehandle — even one never opened, or opened later in
   the source — never a sub call (perl returns false/undef at runtime rather
   than failing to compile). */
NodePtr Parser::parseFhArg(bool parens) {
    if (check(TK::IDENT) && peek(1).kind != TK::LPAREN && peek(1).kind != TK::ARROW) {
        auto t = std::make_unique<Node>(); t->kind = NK::Typeglob;
        t->name = cur().text; t->line = cur().line;
        advance();
        return t;
    }
    return parseListOpArg(parens);
}

/* low-precedence: or / xor (below assignment) */
NodePtr Parser::parseLowOr() {
    auto lhs = parseLowAnd();
    while (check(TK::KW_OR) || (cur().kind == TK::IDENT && cur().text == "xor")) {
        bool isXor = check(TK::IDENT);
        int line = cur().line; advance();
        NodePtr rhs = parseOrRhs();
        /* `and` binds tighter than or/xor: `A or B and C` is A or (B and C). */
        while (check(TK::KW_AND)) {
            int aline = cur().line; advance();
            rhs = makeBin("&&", std::move(rhs), parseOrRhs(), aline);
        }
        lhs = isXor ? makeLogicalXor(std::move(lhs), std::move(rhs), line)
                    : makeBin("||", std::move(lhs), std::move(rhs), line);
    }
    return lhs;
}

/* low-precedence: and (below assignment) */
NodePtr Parser::parseLowAnd() {
    auto lhs = parseLowNot();
    while (check(TK::KW_AND)) {
        int line = cur().line; advance();
        NodePtr rhs = parseOrRhs();
        lhs = makeBin("&&", std::move(lhs), std::move(rhs), line);
    }
    return lhs;
}

/* Parse the right-hand side of a low-precedence `or` or `and`.  If the
   next token is a statement keyword (return/last/next/redo/die/warn/
   print/say/printf/push/pop/shift/unshift/eval), parse it as a full
   statement and wrap it in a Block so the short-circuit `||`/`&&`
   codegen treats it as a value.  Otherwise, descend normally through
   parseLowNot.  Note: we must NOT call `parseStmt` here, because the
   inner statement parsers (e.g. `die`) call `parseModifier` which
   consumes the trailing `;` — but the OUTER `parseStmt` (which invoked
   `parseExpr` → `parseLowOr` → `parseOrRhs`) also calls `parseModifier`
   on the resulting BinOp, and that outer call would then misread the
   *next* statement's keyword as a modifier on the whole expression.
   We instead dispatch directly to the body parsers (parseReturn,
   parseDieWarnBody, etc.) which stop BEFORE `parseModifier`, leaving
   the `;` for the outer caller. */
NodePtr Parser::parseOrRhs() {
    TK k = cur().kind;
    int line = cur().line;
    NodePtr stmt;
    if      (k == TK::KW_RETURN) { stmt = parseReturn(); }
    else if (k == TK::KW_DIE)    { advance(); stmt = parseDieWarnBody(true,  line); }
    else if (k == TK::KW_WARN)   { advance(); stmt = parseDieWarnBody(false, line); }
    else if (k == TK::KW_LAST)   { advance(); stmt = parseLastNextRedoBody(NK::Last, line); }
    else if (k == TK::KW_NEXT)   { advance(); stmt = parseLastNextRedoBody(NK::Next, line); }
    else if (k == TK::KW_REDO)   { advance(); auto n = std::make_unique<Node>(); n->kind = NK::Redo; n->line = line; stmt = std::move(n); }
    else if (k == TK::KW_PRINT)  { stmt = parsePrint(false); }
    else if (k == TK::KW_SAY)    { stmt = parsePrint(true);  }
    else if (k == TK::KW_PUSH)   { stmt = parsePush();       }
    else if (k == TK::KW_UNSHIFT){ stmt = parseUnshift();    }
    else if (k == TK::KW_PRINTF) {
        /* D225: same body as a statement printf. The `;` stays for the
           outer statement. The value wrapped below is still 1 for
           `and printf` (a true print); `return printf` uses the body
           directly so the character count is the return value. */
        advance();
        stmt = parsePrintfBody(line);
    }
    else {
        /* #11: `or` binds looser than the comma: `A or B, C` is
           `A or (B, C)` (Archive::Tar's `... or $self->_error(...), return;`) */
        NodePtr first = parseLowNot();
        if (!check(TK::COMMA)) return first;
        auto list = std::make_unique<Node>(); list->kind = NK::ArrayLit; list->line = line;
        list->args.push_back(std::move(first));
        while (match(TK::COMMA)) {
            if (check(TK::SEMI) || check(TK::EOF_TOK) || check(TK::RPAREN) ||
                check(TK::RBRACE) || check(TK::RBRACKET) || isModifier()) break;
            list->args.push_back(parseLowNot());
        }
        return list;
    }
    bool isPrint = (stmt->kind == NK::PrintStmt || stmt->kind == NK::SayStmt ||
                    stmt->kind == NK::PrintfStmt);
    NodeList stmts;
    stmts.push_back(std::move(stmt));
    if (isPrint) {
        /* D147: a print RHS yields true, so `A and print B or C` skips C. */
        auto one = std::make_unique<Node>(); one->kind = NK::ExprStmt;
        one->left = makeInt(1, line); one->line = line;
        stmts.push_back(std::move(one));
    }
    return makeBlock(std::move(stmts), line);
}

/* low-precedence: not (below assignment) */
NodePtr Parser::parseLowNot() {
    if (check(TK::KW_NOT)) {
        /* W23/D136: `not => 1` — real Perl auto-quotes EVERY bareword
           before =>, including `not` (verified: (not => 1) is a string
           key "not"). The unary-not dispatch here would otherwise eat
           the KW_NOT and die on the following '=>'. */
        if (pos_ + 1 < toks_.size() && toks_[pos_ + 1].kind == TK::FATARROW) {
            int line = cur().line;
            std::string key = cur().text;
            advance();
            return makeStr(key, line);
        }
        /* Hash-key context: a STANDALONE `not` is the literal string key
           "not" (real Perl: $h{not}, $h{not} // [], @{$_[0]->not // []} —
           Mojo's generated accessors are named after keywords like
           `not`/`and`). parsePrimary already skips its unary-not dispatch
           in key context (inKeyContext_ guard) and its string-key path
           returns "not"; but parseLowNot runs BEFORE parsePrimary in the
           parseExpr chain (parseLowOr -> parseLowAnd -> parseLowNot), so
           without this guard it ate the KW_NOT as `!` and left the closing
           `}` unconsumed ("unexpected token '}'"). A `not` that IS followed
           by an operand starter is still the unary operator ($h{not 0} is
           !0 as the key, verified against real Perl); the standalone form
           falls through to parsePrimary's string-key path. */
        if (inKeyContext_) {
            TK nk = pos_ + 1 < toks_.size() ? toks_[pos_ + 1].kind : TK::EOF_TOK;
            if (nk == TK::RBRACE || nk == TK::COMMA || nk == TK::SEMI ||
                nk == TK::FATARROW || nk == TK::EOF_TOK)
                return parseAssign();   /* standalone: string key "not" */
        }
        int line = cur().line; advance();
        return makeUnary("!", parseLowNot(), line);
    }
    return parseAssign();
}

NodePtr Parser::parseAssign() {
    auto lhs = parseTernary();
    int line = cur().line;
    if (check(TK::ASSIGN)) {
        advance();
        auto rhs = parseAssign();
        /* *alias = \&sub copies the prototype so later `alias(...)` sees it. */
        if (lhs && lhs->kind == NK::Typeglob && rhs && rhs->kind == NK::RefSub) {
            if (const std::string *pr = lookupProto(rhs->name))
                rememberProto(lhs->name, *pr);
        }
        auto n = std::make_unique<Node>(); n->kind = NK::Assign;
        n->left = std::move(lhs); n->right = std::move(rhs); n->line = line;
        return n;
    }
    /* compound assignment */
    TK k = cur().kind;
    /* x= is two tokens (IDENT "x" followed by ASSIGN) */
    bool isXAssign = (k == TK::IDENT && cur().text == "x" && peek(1).kind == TK::ASSIGN);
    if (isXAssign || k == TK::PLUS_ASSIGN || k == TK::MINUS_ASSIGN ||
        k == TK::STAR_ASSIGN || k == TK::SLASH_ASSIGN || k == TK::DOT_ASSIGN ||
        k == TK::PERCENT_ASSIGN || k == TK::POW_ASSIGN ||
        k == TK::OR_ASSIGN || k == TK::AND_ASSIGN || k == TK::DEFINED_OR_ASSIGN ||
        k == TK::BITAND_ASSIGN || k == TK::BITOR_ASSIGN || k == TK::BITXOR_ASSIGN ||
        k == TK::LSHIFT_ASSIGN || k == TK::RSHIFT_ASSIGN || k == TK::X_ASSIGN) {
        std::string op;
        if (isXAssign) { advance(); advance(); op = "x"; } /* skip 'x' and '=' */
        else {
            advance();
            switch (k) {
                case TK::PLUS_ASSIGN:     op = "+";  break;
                case TK::MINUS_ASSIGN:    op = "-";  break;
                case TK::STAR_ASSIGN:     op = "*";  break;
                case TK::SLASH_ASSIGN:    op = "/";  break;
                case TK::DOT_ASSIGN:      op = ".";  break;
                case TK::PERCENT_ASSIGN:  op = "%";  break;
                case TK::POW_ASSIGN:      op = "**"; break;
                case TK::OR_ASSIGN:       op = "||"; break;
                case TK::AND_ASSIGN:      op = "&&"; break;
                case TK::DEFINED_OR_ASSIGN: op = "//"; break;
                case TK::BITAND_ASSIGN:   op = "&";  break;
                case TK::BITOR_ASSIGN:    op = "|";  break;
                case TK::BITXOR_ASSIGN:   op = "^";  break;
                case TK::LSHIFT_ASSIGN:   op = "<<"; break;
                case TK::RSHIFT_ASSIGN:   op = ">>"; break;
                default: op = "x"; break;
            }
        }
        auto rhs = parseAssign();
        auto n = std::make_unique<Node>(); n->kind = NK::CompoundAssign;
        n->sval = op; n->left = std::move(lhs); n->right = std::move(rhs); n->line = line;
        return n;
    }
    return lhs;
}

NodePtr Parser::parseRange() {
    auto lhs = parseOr();
    if (!check(TK::DOTDOT)) return lhs;
    int line = cur().line;
    advance();
    auto rhs = parseOr();
    auto n = std::make_unique<Node>();
    n->kind = NK::Range; n->line = line;
    n->left = std::move(lhs); n->right = std::move(rhs);
    return n;
}

NodePtr Parser::parseTernary() {
    auto cond = parseRange();
    if (!match(TK::QUESTION)) return cond;
    int line = cur().line;
    auto then = parseExpr();
    consume(TK::COLON, ":");
    auto els = parseExpr();
    /* represent as if-expression; use BinOp "?:" */
    auto n = std::make_unique<Node>(); n->kind = NK::BinOp; n->sval = "?:"; n->line = line;
    n->cond = std::move(cond); n->left = std::move(then); n->right = std::move(els);
    return n;
}

NodePtr Parser::parseOr() {
    auto lhs = parseAnd();
    while (check(TK::OR2) || check(TK::DEFINED_OR)) {
        int line = cur().line;
        std::string op = check(TK::DEFINED_OR) ? "//" : "||";
        advance();
        /* `EXPR || next/last/redo` (pl2pm's `$x =~ s/.../.../ || next`)
           — the control-flow keyword as the RHS: parse it as a
           statement-body (no `;` consumed) and wrap in a Block exactly
           like parseOrRhs's low-precedence `or` handling, so the
           short-circuit codegen sees a value. */
        if (check(TK::KW_NEXT) || check(TK::KW_LAST) || check(TK::KW_REDO) ||
            check(TK::KW_RETURN)) {   /* D155: `$x || return` */
            NodePtr stmt;
            if      (check(TK::KW_RETURN)) { stmt = parseReturn(); }
            else if (check(TK::KW_LAST)) { advance(); stmt = parseLastNextRedoBody(NK::Last, line); }
            else if (check(TK::KW_NEXT)) { advance(); stmt = parseLastNextRedoBody(NK::Next, line); }
            else                         { advance(); auto n = std::make_unique<Node>(); n->kind = NK::Redo; n->line = line; stmt = std::move(n); }
            NodeList b; b.push_back(std::move(stmt));
            auto rhs = makeBlock(std::move(b), line);
            lhs = makeBin(op, std::move(lhs), std::move(rhs), line);
            continue;
        }
        /* D194: `call() || print FH $x` (splain). `print`/`say`/`printf`
           are statement keywords, so parseAnd() never sees them. Same
           body parsers as low-precedence `or` (parseOrRhs); codegen's
           short-circuit RHS runs the statement. */
        if (check(TK::KW_PRINT) || check(TK::KW_SAY) || check(TK::KW_PRINTF)) {
            NodePtr rhs = parseOrRhs();
            lhs = makeBin(op, std::move(lhs), std::move(rhs), line);
            continue;
        }
        auto rhs = parseAnd();
        lhs = makeBin(op, std::move(lhs), std::move(rhs), line);
    }
    return lhs;
}

NodePtr Parser::parseAnd() {
    auto lhs = parseBitOr();
    while (check(TK::AND2)) {
        int line = cur().line; advance();
        if (check(TK::KW_NEXT) || check(TK::KW_LAST) || check(TK::KW_REDO) ||
            check(TK::KW_RETURN)) {   /* D155: `$x || return` */
            NodePtr stmt;
            if      (check(TK::KW_RETURN)) { stmt = parseReturn(); }
            else if (check(TK::KW_LAST)) { advance(); stmt = parseLastNextRedoBody(NK::Last, line); }
            else if (check(TK::KW_NEXT)) { advance(); stmt = parseLastNextRedoBody(NK::Next, line); }
            else                         { advance(); auto n = std::make_unique<Node>(); n->kind = NK::Redo; n->line = line; stmt = std::move(n); }
            NodeList b; b.push_back(std::move(stmt));
            auto rhs = makeBlock(std::move(b), line);
            lhs = makeBin("&&", std::move(lhs), std::move(rhs), line);
            continue;
        }
        /* D194: `call() && print ...`, same as the `||` case above. */
        if (check(TK::KW_PRINT) || check(TK::KW_SAY) || check(TK::KW_PRINTF)) {
            NodePtr rhs = parseOrRhs();
            lhs = makeBin("&&", std::move(lhs), std::move(rhs), line);
            continue;
        }
        auto rhs = parseBitOr();
        lhs = makeBin("&&", std::move(lhs), std::move(rhs), line);
    }
    return lhs;
}

NodePtr Parser::parseBitOr() {
    auto lhs = parseBitAnd();
    while (check(TK::OR) || check(TK::CARET)) {
        int line = cur().line;
        std::string op = check(TK::CARET) ? "^" : "|";
        advance();
        auto rhs = parseBitAnd();
        lhs = makeBin(op, std::move(lhs), std::move(rhs), line);
    }
    return lhs;
}

NodePtr Parser::parseBitAnd() {
    auto lhs = parseNot();
    while (check(TK::AND)) {
        int line = cur().line; advance();
        auto rhs = parseNot();
        lhs = makeBin("&", std::move(lhs), std::move(rhs), line);
    }
    return lhs;
}

NodePtr Parser::parseNot() {
    if (check(TK::NOT)) {
        int line = cur().line; advance();
        return makeUnary("!", parseNot(), line);
    }
    return parseCmp();
}

NodePtr Parser::parseShift() {
    auto lhs = parseAdd();
    while (check(TK::LSHIFT) || check(TK::RSHIFT)) {
        std::string op = check(TK::LSHIFT) ? "<<" : ">>";
        advance();
        int line = cur().line;
        auto rhs = parseAdd();
        lhs = makeBin(op, std::move(lhs), std::move(rhs), line);
    }
    return lhs;
}

NodePtr Parser::parseBinding() {
    /* D236: =~ !~ bind tighter than * / + . << and looser than unary and **.
       The LHS is a unary/pow term, not the arithmetic expression. */
    auto lhs = parseUnary();
    while (check(TK::BIND) || check(TK::NBIND)) {
        bool negated = check(TK::NBIND);
        int line = cur().line; advance();
        if (check(TK::SUBST)) {
            std::string txt = cur().text; advance();
            size_t s1 = txt.find('\x01'), s2 = txt.find('\x01', s1 + 1);
            auto n = std::make_unique<Node>(); n->kind = NK::RegexSubst; n->line = line;
            n->left  = std::move(lhs);
            n->sval  = txt.substr(0, s1);                       /* pattern */
            n->name  = txt.substr(s1 + 1, s2 - s1 - 1)         /* replacement */
                     + "\x01" + txt.substr(s2 + 1);             /* flags */
            if (NodePtr interp = interpRegexPattern(n->sval, line, txt.substr(s2 + 1)))
                n->right = std::move(interp);   /* pattern built at runtime */
            lhs = std::move(n);
            if (negated) {
                /* Real perl accepts `$x !~ s///` (Mojo/Template.pm's
                   `$line !~ s/\\\\$/\\\n/`): the substitution still runs,
                   and the expression's value negates s///'s result —
                   "" when nothing matched (→ 1), the count otherwise
                   (→ ""). Verified against 5.44. perlc's s/// already
                   returns ""/count exactly like perl, so wrapping in `!`
                   reproduces the semantics; the old hard rejection was
                   wrong. */
                lhs = makeUnary("!", std::move(lhs), line);
            }
        } else if (check(TK::REGEX)) {
            std::string txt = cur().text; advance();
            size_t sep = txt.find('\x01');
            std::string pat = txt.substr(0, sep);
            std::string flags = (sep != std::string::npos) ? txt.substr(sep + 1) : "";
            if (NodePtr interp = interpRegexPattern(pat, line, flags)) {
                auto n = std::make_unique<Node>(); n->kind = NK::RegexMatchInterp;
                n->line = line;
                n->left = std::move(lhs);
                n->right = std::move(interp);
                n->name = flags;
                n->ival = negated ? 1 : 0;
                lhs = std::move(n);
            } else {
                auto n = std::make_unique<Node>(); n->kind = NK::RegexMatch; n->line = line;
                n->left = std::move(lhs);
                n->sval = pat;
                n->name = flags;
                n->ival = negated ? 1 : 0;
                lhs = std::move(n);
            }
        } else if (check(TK::TR)) {
            std::string txt = cur().text; advance();
            auto n = std::make_unique<Node>(); n->kind = NK::TrOp; n->line = line;
            n->left = std::move(lhs);
            n->sval = txt; /* search\x01replace\x01flags */
            lhs = std::move(n);
            if (negated) {
                /* Same as `!~ s///` above: real perl accepts `$x !~
                   tr///` (the translation runs, the count is negated —
                   verified against 5.44). perlc's tr/// returns the
                   count (0 when nothing translated, falsy), so `!`
                   reproduces the semantics. */
                lhs = makeUnary("!", std::move(lhs), line);
            }
        } else {
            /* W28: the pattern side of =~/!~ may be ANY expression —
               real Perl compiles the RHS's string value as a regex at
               runtime (m/$var/); Encode/Alias.pm's `$alias =~ $key`
               and `$s =~ $var` in general. Previously the only accepted
               shapes here were the literal /regex/, s///, tr/// tokens,
               so a variable pattern was a hard parse error. A bareword
               RHS is still NOT allowed to fall in here as a string
               (real Perl would treat a bareword as a sub call/string —
               and the practical real-world shapes all use a variable or
               a parenthesized/dereferenced expression), so the arg is
               parsed as a normal binding-level expression via
               parseShift() — the same precedence level real Perl gives
               the pattern operand (it binds tighter than comparison,
               looser than unary). */
            if (check(TK::SEMI) || check(TK::EOF_TOK) ||
                check(TK::RPAREN) || check(TK::RBRACE) ||
                check(TK::RBRACKET) || check(TK::COMMA) ||
                check(TK::FATARROW) || isModifier())
                throw std::runtime_error(parseErrPrefix(line) +
                    "Expected /regex/ or s/// or tr/// after =~");
            auto n = std::make_unique<Node>(); n->kind = NK::RegexMatchExpr; n->line = line;
            n->left = std::move(lhs);
            n->right = parseBinding();   /* pattern expression (same level) */
            n->ival = negated ? 1 : 0;
            lhs = std::move(n);
        }
    }
    return lhs;
}

NodePtr Parser::parseCmp() {
    /* D236: comparisons sit outside << + . * =~. */
    auto lhs = parseShift();
    int line = cur().line;
    TK k = cur().kind;
    std::string ident = (k == TK::IDENT) ? cur().text : "";

    auto isCmpOp = [&]() {
        switch (k) {
            case TK::EQ: case TK::NE: case TK::LT: case TK::GT: case TK::LE: case TK::GE:
            case TK::SPACESHIP:
                return true;
            case TK::IDENT:
                return ident == "eq" || ident == "ne" || ident == "lt" ||
                       ident == "gt" || ident == "le" || ident == "ge" ||
                       ident == "cmp";
            default: return false;
        }
    };

    while (isCmpOp()) {
        std::string op;
        if (k == TK::IDENT) op = ident;
        else {
            switch (k) {
                case TK::EQ:       op = "==";  break; case TK::NE:  op = "!="; break;
                case TK::LT:       op = "<";   break; case TK::GT:  op = ">";  break;
                case TK::LE:       op = "<=";  break; case TK::GE:  op = ">="; break;
                case TK::SPACESHIP:op = "<=>";  break;
                default: break;
            }
        }
        advance();
        auto rhs = parseShift();
        lhs = makeBin(op, std::move(lhs), std::move(rhs), line);
        line = cur().line; k = cur().kind;
        ident = (k == TK::IDENT) ? cur().text : "";
    }
    return lhs;
}

NodePtr Parser::parseAdd() {
    auto lhs = parseMul();
    while (check(TK::PLUS) || check(TK::MINUS) || check(TK::DOT)) {
        int line = cur().line;
        std::string op(1, check(TK::DOT) ? '.' : (check(TK::PLUS) ? '+' : '-'));
        advance();
        auto rhs = parseMul();
        lhs = makeBin(op, std::move(lhs), std::move(rhs), line);
    }
    return lhs;
}

NodePtr Parser::parseMul() {
    auto lhs = parseBinding();
    while (check(TK::STAR) || check(TK::SLASH) || check(TK::PERCENT) ||
           (cur().kind == TK::IDENT && cur().text == "x" && peek(1).kind != TK::ASSIGN)) {
        int line = cur().line;
        std::string op;
        if (check(TK::STAR))  op = "*";
        else if (check(TK::SLASH)) op = "/";
        else if (check(TK::PERCENT)) op = "%";
        else op = "x"; /* IDENT "x" */
        advance();
        auto rhs = parseBinding();
        lhs = makeBin(op, std::move(lhs), std::move(rhs), line);
    }
    return lhs;
}

NodePtr Parser::parseUnary() {
    int line = cur().line;
    /* `-name =>` is the string "-name" (Getopt/Pod::Usage option keys). */
    if (check(TK::MINUS) && peek(1).kind == TK::IDENT &&
        peek(2).kind == TK::FATARROW) {
        advance(); /* - */
        std::string nm = cur().text; advance();
        return makeStr("-" + nm, line);
    }
    if (check(TK::MINUS)) { advance(); return makeUnary("-", parsePow(), line); }
    if (check(TK::NOT))   { advance(); return makeUnary("!", parsePow(), line); }
    if (check(TK::TILDE)) { advance(); return makeUnary("~", parsePow(), line); }
    /* W19 (found while fixing `use constant B => A + 1`): unary plus —
       real Perl's "+EXPR" is an explicit no-op ("unary plus ... has no
       effect whatsoever, even on strings"). It appeared here as the
       argument-start of a bareword call's operand (`A + 1` parsed as
       A(+1)); parsePrimary had no case for it and threw "unexpected
       token '+'". Return the operand unchanged. */
    if (check(TK::PLUS)) { advance(); return parsePow(); }
    /* `&$scalar` / `&$scalar(args)` — call a code reference stored in a
       scalar variable. Found verbatim in /usr/bin/splain: `&$olddie if
       defined $olddie` and in /usr/bin/zipdetails: `&$olddie("...")`.
       Desugars to `$scalar->(...)` (CallCodeRef with optional args). */
    if (check(TK::AND) && peek(1).kind == TK::SCALAR) {
        advance(); /* & */
        advance(); /* $ */
        std::string varName = cur().text; advance();
        auto n = std::make_unique<Node>(); n->kind = NK::CallCodeRef;
        n->left = makeScalar(varName, line);
        n->sval = "amp";   /* &$name(...) may hold a sub NAME (no strict refs) */
        n->line = line;
        /* Optional parenthesized args: `&$scalar(args)` */
        if (check(TK::LPAREN)) {
            advance();
            while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
                n->args.push_back(parseExpr());
                if (!match(TK::COMMA)) break;
            }
            consume(TK::RPAREN, ")");
        }
        else n->args.push_back(currentArgsNode(line));   /* D299: `&$code;` */
        return n;
    }
    /* `&{EXPR}` / `&{EXPR}(args)` — call a code reference obtained from
       a runtime expression (encoding.pm: `&{$tries[1]}()`). Same
       desugaring as `&$scalar` (CallCodeRef), but the ref is a computed
       expression rather than a bare scalar name. */
    if (check(TK::AND) && peek(1).kind == TK::LBRACE) {
        advance(); /* & */
        advance(); /* { */
        auto inner = parseExpr();
        consume(TK::RBRACE, "}");
        auto n = std::make_unique<Node>(); n->kind = NK::CallCodeRef;
        n->left = std::move(inner); n->line = line;
        n->sval = "amp";
        if (check(TK::LPAREN)) {
            advance();
            while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
                n->args.push_back(parseExpr());
                if (!match(TK::COMMA)) break;
            }
            consume(TK::RPAREN, ")");
        } else {
            n->args.push_back(currentArgsNode(line));   /* D299: `&{EXPR};` */
        }
        return n;
    }
    if (check(TK::PLUS_PLUS)) {
        advance(); return makeUnary("pre++", parsePostfix(), line);
    }
    if (check(TK::MINUS_MINUS)) {
        advance(); return makeUnary("pre--", parsePostfix(), line);
    }
    return parsePow();
}

NodePtr Parser::parsePow() {
    auto lhs = parsePostfix();
    if (!check(TK::STAR_STAR)) return lhs;
    int line = cur().line;
    advance();
    auto rhs = parsePow(); /* right-associative */
    return makeBin("**", std::move(lhs), std::move(rhs), line);
}

/* $h{"a","b"} — real Perl's multi-dimensional-emulation hash key: a
   comma-separated list inside a single (non-slice) hash subscript is
   joined into one composite key with the $; separator (default
   "\x1c", SUBSEP) — `$h{"a","b"}` is `$h{"a" . $; . "b"}`, NOT a
   two-element slice (that needs `@h{...}`, a different sigil/node
   entirely — HashSlice already handles its own comma-list correctly
   and must not be touched). Every single-key subscript site
   previously called `parseExpr()` directly, which doesn't consume a
   following comma at all, so `$h{"a","b"}` was a hard "expected } but
   got ','" parse error. Found via a real
   /usr/bin/callgrind_annotate script: `$compressed{$context,$index}`.
   `$;`'s *value* itself is not independently settable in this
   codebase (real Perl allows `local $; = ...`, vanishingly rare in
   practice) — the default SUBSEP is hardcoded, matching real Perl's
   own default and every realistic use of this idiom. */
NodePtr Parser::parseHashKeySingle() {
    int line = cur().line;
    inKeyContext_ = true;
    auto key = parseExpr();
    if (check(TK::COMMA)) {
        NodeList parts;
        parts.push_back(std::move(key));
        while (match(TK::COMMA)) {
            if (check(TK::RBRACE)) break; /* tolerate a trailing comma */
            parts.push_back(parseExpr());
        }
        NodePtr composite = std::move(parts[0]);
        for (size_t i = 1; i < parts.size(); i++) {
            composite = makeBin(".", std::move(composite), makeStr("\x1c", line), line);
            composite = makeBin(".", std::move(composite), std::move(parts[i]), line);
        }
        key = std::move(composite);
    }
    inKeyContext_ = false;
    return key;
}

NodePtr Parser::parseSubscript(NodePtr base, int line) {
    /* consume -> then [ or { */
    /* also handles adjacent [] {} (no -> needed after first subscript) */
    /* D249: (LIST)[i,j,k] is a slice. $ref->[i,j] is the comma
       operator (one index, the last value). */
    auto parseBracketIndices = [&](NodeList &idxs) -> bool {
        bool slice = false;
        if (check(TK::RBRACKET) || check(TK::EOF_TOK)) return false;
        idxs.push_back(parseExpr());
        while (match(TK::COMMA) || match(TK::FATARROW)) {
            slice = true;
            if (check(TK::RBRACKET) || check(TK::EOF_TOK)) break;
            idxs.push_back(parseExpr());
        }
        return slice;
    };
    auto isListSliceBase = [](NK k) {
        return k == NK::ArrayLit || k == NK::Call || k == NK::MethodCall ||
               k == NK::CallCodeRef || k == NK::MapFunc || k == NK::GrepFunc ||
               k == NK::SortFunc || k == NK::ReverseFunc || k == NK::CallerFunc ||
               k == NK::GmtimeFunc || k == NK::LocaltimeFunc ||
               k == NK::StatFunc || k == NK::LstatFunc;
    };
    for (;;) {
        if (check(TK::ARROW)) {
            advance();
            if (check(TK::LBRACKET)) {
                advance();
                NodeList idxs;
                parseBracketIndices(idxs);
                consume(TK::RBRACKET, "]");
                /* $ref->[3,1] is one index: the comma operator, last
                   value wins. A real slice is @$ref[3,1] or (LIST)[3,1]. */
                NodePtr idx;
                if (!idxs.empty()) {
                    idx = std::move(idxs[0]);
                    for (size_t i = 1; i < idxs.size(); i++)
                        idx = makeBin(",", std::move(idx), std::move(idxs[i]), line);
                }
                auto n = std::make_unique<Node>(); n->kind = NK::ArrowDeref;
                n->sval = "array"; n->left = std::move(base);
                n->right = std::move(idx); n->line = line;
                n->name = "->";   /* #11: explicit arrow: `f()->[0]` derefs the result */
                base = std::move(n);
                continue;
            }
            if (check(TK::LBRACE)) {
                advance();
                auto key = parseHashKeySingle();
                consume(TK::RBRACE, "}");
                auto n = std::make_unique<Node>(); n->kind = NK::ArrowDeref;
                n->sval = "hash"; n->left = std::move(base);
                n->right = std::move(key); n->line = line;
                base = std::move(n);
                continue;
            }
            if (check(TK::LPAREN)) {
                /* $code_ref->(args) */
                advance();
                auto n = std::make_unique<Node>(); n->kind = NK::CallCodeRef;
                n->left = std::move(base); n->line = line;
                while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
                    n->args.push_back(parseExpr());
                    if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
                }
                consume(TK::RPAREN, ")");
                base = std::move(n);
                continue;
            }
            /* Postfix dereference: $r->@* / $r->%* / $r->$* / $r->@[$i,$j] / $r->%{...} */
            if (check(TK::ARRAY)) {
                advance();
                if (check(TK::STAR)) {   /* $r->@* */
                    advance();
                    auto n = std::make_unique<Node>(); n->kind = NK::PostfixDeref;
                    n->sval = "all_array"; n->left = std::move(base); n->line = line;
                    base = std::move(n);
                    continue;
                }
                if (check(TK::LBRACKET)) {  /* $r->@[$i,$j,...] */
                    advance();
                    /* Emit ArrowDeref("array") with base=$r, but with implicit
                       array-ref from the postfix deref. We model the slice as
                       ArraySlice with left = the ref expr so the existing
                       ArraySlice codegen path picks it up. */
                    auto refExpr = std::move(base);
                    auto n = std::make_unique<Node>(); n->kind = NK::ArraySlice;
                    n->left  = std::move(refExpr);
                    n->line  = line;
                    while (!check(TK::RBRACKET) && !check(TK::EOF_TOK)) {
                        n->args.push_back(parseExpr());
                        if (!match(TK::COMMA)) break;
                    }
                    consume(TK::RBRACKET, "]");
                    base = std::move(n);
                    continue;
                }
                /* $r->@  (no *, no [...]) — error */
                throw std::runtime_error(parseErrPrefix(line) +
                    "expected '*' or '[' after '->@'");
            }
            if (check(TK::HASH)) {
                advance();
                if (check(TK::STAR)) {   /* $r->%* */
                    advance();
                    auto n = std::make_unique<Node>(); n->kind = NK::PostfixDeref;
                    n->sval = "all_hash"; n->left = std::move(base); n->line = line;
                    base = std::move(n);
                    continue;
                }
                if (check(TK::LBRACE)) {  /* $r->%{k1,k2} */
                    advance();
                    auto refExpr = std::move(base);
                    auto n = std::make_unique<Node>(); n->kind = NK::HashSlice;
                    n->left  = std::move(refExpr);
                    n->line  = line;
                    inKeyContext_ = true;
                    while (!check(TK::RBRACE) && !check(TK::EOF_TOK)) {
                        n->args.push_back(parseExpr());
                        if (!match(TK::COMMA)) break;
                    }
                    inKeyContext_ = false;
                    consume(TK::RBRACE, "}");
                    base = std::move(n);
                    continue;
                }
                throw std::runtime_error(parseErrPrefix(line) +
                    "expected '*' or '{' after '->%'");
            }
            /* ->$var(args) — DYNAMIC method dispatch: the method name is
               whatever $var evaluates to at runtime (real Perl's
               $obj->$meth(...) accessors/dispatch-table idiom). */
            if (check(TK::SCALAR)) {
                /* The lexer emits `$name` as SCALAR("$") + IDENT("name")
                   (or one SCALAR token for the `$::name`/`$#arr`/`$^X`
                   special forms) — normalize both spellings. */
                std::string varName = cur().text;
                size_t methodConsume = 1; /* tokens to eat for the name */
                if (varName == "$") {
                    if (peek(1).kind == TK::IDENT) {
                        varName = peek(1).text;
                        methodConsume = 2;
                    } else
                        varName = "$";
                } else if (varName.size() > 1 && varName[0] == '$')
                    varName = varName.substr(1);
                /* `->$_` is the implicit-$_ glob — only a dynamic METHOD
                   call when followed by '('. `$obj->$name` is a method
                   call with or without parentheses (Pod::Man
                   `$self->$coderef`). */
                TK after = peek(methodConsume).kind;
                bool dynCall = varName != "$" || after == TK::LPAREN ||
                               after == TK::LBRACKET || after == TK::LBRACE;
                if (dynCall) {
                    for (size_t ci = 0; ci < methodConsume; ci++) advance();
                    auto n = std::make_unique<Node>(); n->kind = NK::MethodCall;
                    n->sval = ""; /* dynamic: name from n.right */
                    n->right = makeScalar(varName, line);
                    n->left = std::move(base); n->line = line;
                    if (check(TK::LPAREN)) {
                        advance();
                        while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
                            n->args.push_back(parseExpr());
                            if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
                        }
                        consume(TK::RPAREN, ")");
                    }
                    base = std::move(n);
                    continue;
                }
            }
            if (check(TK::SCALAR) && peek(1).kind == TK::STAR) { /* $r->$* */
                advance();  /* skip $ */
                advance();  /* skip * */
                auto n = std::make_unique<Node>(); n->kind = NK::PostfixDeref;
                n->sval = "scalar"; n->left = std::move(base); n->line = line;
                base = std::move(n);
                continue;
            }
            /* ->method(args), ->SUPER::method(args) — method call
               Accept any identifier-like token (keywords can be method names) */
            if ([&]{ const std::string &t = cur().text;
                     if (t.empty()) return false;
                     if (!isalpha((unsigned char)t[0]) && t[0]!='_') return false;
                     return t.find_first_not_of("abcdefghijklmnopqrstuvwxyz"
                                                "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                                "0123456789_:") == std::string::npos; }()) {
                std::string method = cur().text; advance();
                auto n = std::make_unique<Node>(); n->kind = NK::MethodCall;
                n->sval = method; n->left = std::move(base); n->line = line;
                /* D301: `->can('NAME')` may return a native function */
                if (method == "can" && check(TK::LPAREN) && peek(1).kind == TK::STRING)
                    canNames_.insert(peek(1).text);
                /* store caller package for SUPER dispatch */
                if (method.substr(0, 7) == "SUPER::")
                    n->name = currentPackage_;
                if (check(TK::LPAREN)) {
                    advance();
                    while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
                        n->args.push_back(parseExpr());
                        if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
                    }
                    consume(TK::RPAREN, ")");
                }
                base = std::move(n);
                continue;
            }
            /* -> not followed by [ or { or ( or IDENT: stop */
            break;
        }
        /* adjacent subscripts after any subscriptable kind — implies implicit -> */
        auto isSubscriptableK = [](NK k) {
            return k == NK::ArrowDeref || k == NK::ArrayElem || k == NK::HashElem ||
                   k == NK::MethodCall || k == NK::CallCodeRef || k == NK::DerefScalar ||
                   k == NK::SortFunc || k == NK::MapFunc || k == NK::GrepFunc ||
                   k == NK::ReverseFunc || k == NK::ArrayLit || k == NK::Call ||
                   k == NK::CallerFunc || k == NK::PostfixDeref ||
                   k == NK::ArraySlice || k == NK::HashSlice ||
                   k == NK::ScalarVar;
        };
        /* D63: $$name[idx] / $$name{key} — real Perl defines this as
           ${name}[idx] / ${name}{key}, i.e. $name->[idx] / $name->{key}:
           $name itself is the array/hash ref to index, with only ONE
           level of dereference total. Before this fix, a bare `DerefScalar`
           base here (from $$name with no subscript yet, see parsePrimary)
           was used as-is as the ArrowDeref's base, which instead compiled
           as "dereference $name as a scalar first, THEN deref+index THAT
           result as an array/hash" — an extra, incorrect layer of
           indirection. Unwrapping to the DerefScalar's own inner scalar
           node here (once, for exactly this adjacent-subscript case) gives
           the correct single-deref semantics; it doesn't affect a
           subsequent chained subscript ($$aref[0][1]), since by then
           `base` is already an ArrowDeref, not a DerefScalar, so this
           branch is simply skipped. The EXPLICIT arrow form ($$ref->[0])
           is a genuinely different, correctly-already-working double
           deref — untouched, since it goes through the `->` branch above,
           never through this adjacent-subscript one. */
        /* #11: the arrow is optional between subscripts, a call included:
           `$self->{bail_summary}()` is `$self->{bail_summary}->()` */
        if (check(TK::LPAREN) &&
            ((base->kind == NK::ArrowDeref && (base->sval == "hash" || base->sval == "array")) ||
             base->kind == NK::HashElem || base->kind == NK::ArrayElem)) {
            advance();
            auto n = std::make_unique<Node>(); n->kind = NK::CallCodeRef;
            n->left = std::move(base); n->line = line;
            while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
                n->args.push_back(parseExpr());
                if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
            }
            consume(TK::RPAREN, ")");
            base = std::move(n);
            continue;
        }
        if (base->kind == NK::DerefScalar && check(TK::LBRACKET)) {
            advance();
            auto idx = parseExpr();
            consume(TK::RBRACKET, "]");
            auto n = std::make_unique<Node>(); n->kind = NK::ArrowDeref;
            n->sval = "array"; n->left = std::move(base->left);
            n->right = std::move(idx); n->line = line;
            base = std::move(n);
            continue;
        }
        if (base->kind == NK::DerefScalar && check(TK::LBRACE)) {
            advance();
            auto key = parseHashKeySingle();
            consume(TK::RBRACE, "}");
            auto n = std::make_unique<Node>(); n->kind = NK::ArrowDeref;
            n->sval = "hash"; n->left = std::move(base->left);
            n->right = std::move(key); n->line = line;
            base = std::move(n);
            continue;
        }
        /* ${EXPR}{key} / ${EXPR}[idx] — the explicit-brace spelling of
           D63's $$name{key}/$$name[idx]: a subscript immediately after
           `${ EXPR }` means EXPR itself is the array/hash ref to index
           (one level of deref total), exactly like `EXPR->{key}` —
           NOT "scalar-deref EXPR, then subscript that". Before this
           fix, NK::SymbolicDeref (built for the `${ EXPR }` form) had
           no case here at all, so the subscript was silently left
           unconsumed — not a parse error, since it then got re-parsed
           as an unrelated bare-block STATEMENT (`{key}` as its own
           `{ EXPR }` block, its value discarded) immediately following
           the real statement, silently losing the subscript entirely.
           Found via a real Mail::Message-using script's
           `${$mail}{'From'}`. The rarer symbolic-reference-by-string
           form (`${"name"}{key}` meaning %name's element) is not
           specially handled here — it falls through to whatever
           `perl_deref_hash`/`perl_deref_array` do with a non-ref
           argument (currently an empty container), an existing,
           narrower, pre-existing limitation, not a new regression. */
        if (base->kind == NK::SymbolicDeref && check(TK::LBRACKET)) {
            advance();
            auto idx = parseExpr();
            consume(TK::RBRACKET, "]");
            auto n = std::make_unique<Node>(); n->kind = NK::ArrowDeref;
            n->sval = "array"; n->left = std::move(base->left);
            n->right = std::move(idx); n->line = line;
            base = std::move(n);
            continue;
        }
        if (base->kind == NK::SymbolicDeref && check(TK::LBRACE)) {
            advance();
            auto key = parseHashKeySingle();
            consume(TK::RBRACE, "}");
            auto n = std::make_unique<Node>(); n->kind = NK::ArrowDeref;
            n->sval = "hash"; n->left = std::move(base->left);
            n->right = std::move(key); n->line = line;
            base = std::move(n);
            continue;
        }
        if (isSubscriptableK(base->kind) && check(TK::LBRACKET)) {
            advance();
            NodeList idxs;
            (void)parseBracketIndices(idxs);
            consume(TK::RBRACKET, "]");
            /* (gmtime($t))[5,4,3] and (grep)[-1] are list slices,
               one index included. The arrow form (LIST)->[i] is the
               branch above and stays a scalar subscript. $x[3,1] is
               the comma operator (multidimensional subscript). */
            if (isListSliceBase(base->kind)) {
                auto n = std::make_unique<Node>(); n->kind = NK::ArraySlice;
                n->line = line; n->sval = "list";
                n->args = std::move(idxs);
                n->left = std::move(base);
                base = std::move(n);
            } else {
                NodePtr idx;
                if (!idxs.empty()) {
                    idx = std::move(idxs[0]);
                    for (size_t i = 1; i < idxs.size(); i++)
                        idx = makeBin(",", std::move(idx), std::move(idxs[i]), line);
                }
                auto n = std::make_unique<Node>(); n->kind = NK::ArrowDeref;
                n->sval = "array"; n->left = std::move(base);
                n->right = std::move(idx); n->line = line;
                base = std::move(n);
            }
            continue;
        }
        if (isSubscriptableK(base->kind) && check(TK::LBRACE)) {
            advance();
            auto key = parseHashKeySingle();
            consume(TK::RBRACE, "}");
            auto n = std::make_unique<Node>();
            /* $scalar{key} → HashElem; $ref->{key} → ArrowDeref */
            if (base->kind == NK::ScalarVar) {
                n->kind = NK::HashElem;
                n->name = base->name;
                n->left = std::move(key);
            } else {
                n->kind = NK::ArrowDeref;
                n->sval = "hash";
                n->left = std::move(base);
                n->right = std::move(key);
            }
            n->line = line;
            base = std::move(n);
            continue;
        }
        break;
    }
    return base;
}

NodePtr Parser::parsePostfix() {
    bool bareTok = check(TK::IDENT);
    std::string bareText = bareTok ? cur().text : std::string();
    auto expr = parsePrimary();
    /* D299f: a bareword read as a string (no void warning for it) */
    if (bareTok && expr && expr->kind == NK::StringLit && expr->sval == bareText)
        expr->name = "bareword";
    int ln = expr->line;
    /* enter subscript chain for explicit -> or adjacent [ / { after a subscript kind */
    auto isSubscriptable = [](NK k) {
        return k == NK::ArrowDeref || k == NK::ArrayElem || k == NK::HashElem ||
               k == NK::MethodCall || k == NK::CallCodeRef || k == NK::DerefScalar ||
               k == NK::SymbolicDeref ||
               /* list-producing expressions: (sort)[0], (map)[0], etc. */
               k == NK::SortFunc || k == NK::MapFunc || k == NK::GrepFunc ||
               k == NK::ReverseFunc || k == NK::ArrayLit || k == NK::Call ||
               k == NK::CallerFunc || k == NK::PostfixDeref ||
               k == NK::ArraySlice || k == NK::HashSlice ||
               k == NK::ScalarVar;
    };
    /* W22: `\$ar->[1]` / `\$h{k}` — real Perl's `\` binds looser than
       the subscript, so the ref is of the ELEMENT. A RefScalar base
       followed by an explicit -> (or adjacent subscript) parses as
       RefScalar(ArrowDeref(base, idx)): RefScalar's codegen evaluates
       the full inner expression (the element read) and refs the element
       PV — exactly `\( $ar->[1] )`. */
    if (check(TK::ARROW) ||
        (isSubscriptable(expr->kind) && (check(TK::LBRACKET) || check(TK::LBRACE))) ||
        /* #11: `$h{code}()` / `$a[0]()` */
        ((expr->kind == NK::HashElem || expr->kind == NK::ArrayElem) && check(TK::LPAREN))) {
        expr = parseSubscript(std::move(expr), ln);
    }
    /* post++ / post-- */
    while (check(TK::PLUS_PLUS) || check(TK::MINUS_MINUS)) {
        int line = cur().line;
        std::string op = check(TK::PLUS_PLUS) ? "post++" : "post--";
        advance();
        expr = makeUnary(op, std::move(expr), line);
    }
    return expr;
}

    /* Regex-pattern interpolation: /pat$var/ etc. — when the pattern text
   contains a $ or @ interpolation trigger, the pattern must be built at
   runtime. Returns the pattern's InterpolatedStr AST (via the same
   parseStringInterp scanner string literals use), or nullptr when the
   pattern is static (use the compile-time sval). */
/* #11: under /x a `#` comment (outside a character class, not escaped)
   runs to the end of the line; perl does not interpolate variables there
   (Pod::Simple::BlackBox's pattern comments mention $1 .. $6). */
static std::string stripXComments(const std::string &p) {
    std::string out;
    bool inClass = false;
    for (size_t i = 0; i < p.size(); i++) {
        char c = p[i];
        if (c == '\\' && i + 1 < p.size()) { out += c; out += p[++i]; continue; }
        if (inClass) {
            if (c == ']') inClass = false;
            out += c;
            continue;
        }
        if (c == '[') {
            inClass = true;
            out += c;
            if (i + 1 < p.size() && p[i + 1] == '^') out += p[++i];
            if (i + 1 < p.size() && p[i + 1] == ']') out += p[++i];
            continue;
        }
        if (c == '#') {
            while (i < p.size() && p[i] != '\n') i++;
            if (i < p.size()) out += '\n';
            continue;
        }
        out += c;
    }
    return out;
}

NodePtr Parser::interpRegexPattern(const std::string &patternIn, int line,
                                   const std::string &flags) {
    std::string pattern = flags.find('x') != std::string::npos &&
                                  patternIn.find('#') != std::string::npos
                              ? stripXComments(patternIn) : patternIn;
    for (size_t i = 0; i < pattern.size(); i++) {
        char c = pattern[i];
        if ((c == '$' || c == '@') && i + 1 < pattern.size()) {
            char n2 = pattern[i + 1];
            if (isalnum((unsigned char)n2) || n2 == '_' || n2 == '{' ||
                n2 == '$' || n2 == '{' || (c == '$' && n2 == '{')) {
                /* skip $$ (dollar-dollar = a literal "$" anchor-free sigil) */
                if (c == '$' && n2 == '$' && i + 2 < pattern.size() &&
                    (pattern[i+2] == 'w' || pattern[i+2] == 's'))
                    continue;
                return parseStringInterp(pattern, line, /*regexMode=*/true);
            }
        }
    }
    return nullptr;
}

/* tie VAR, CLASS, LIST. Parens optional. VAR may be a glob
   (`tie *$new, $class, $x`). CLASS may be a bareword, a string, or any
   expression. ival selects the method: 0 TIESCALAR, 1 TIEARRAY,
   2 TIEHASH, 3 TIEHANDLE. Does not consume a trailing semicolon. */
NodePtr Parser::parseTie(int line) {
    advance(); /* tie */
    bool hp = match(TK::LPAREN);
    auto n = std::make_unique<Node>(); n->kind = NK::TieStmt; n->line = line;
    n->left = parseExpr();
    int kind = 0;
    if (n->left) {
        NK k = n->left->kind;
        char sig = (k == NK::My && !n->left->name.empty()) ? n->left->name[0] : 0;
        if (k == NK::ArrayVar || k == NK::DerefArray || sig == '@') kind = 1;
        else if (k == NK::HashVar || k == NK::DerefHash || sig == '%') kind = 2;
        else if (k == NK::Typeglob) kind = 3;
    }
    n->ival = kind;
    /* D257: `tie *OUT, ...` makes OUT a bare filehandle for later
       `print OUT`. */
    if (n->left && n->left->kind == NK::Typeglob && !n->left->left &&
        !n->left->name.empty())
        knownBareFH_.insert(n->left->name);
    match(TK::COMMA);
    /* A bareword class is a string. A quoted class goes through parseExpr
       so a double-quoted token's \x01 marker is stripped. */
    if (check(TK::IDENT) && peek(1).kind != TK::LPAREN && peek(1).kind != TK::ARROW)
        { n->args.push_back(makeStr(cur().text)); advance(); }
    else { n->args.push_back(parseExpr()); }
    /* LIST may use fat commas: `tie %h, 'C', key => 1`. A bareword before
       `=>` is a string. */
    while (check(TK::COMMA) || check(TK::FATARROW)) {
        advance();
        if (hp && check(TK::RPAREN)) break;
        if (check(TK::IDENT) && peek(1).kind == TK::FATARROW) {
            n->args.push_back(makeStr(cur().text));
            advance();
            continue;
        }
        n->args.push_back(parseExpr());
    }
    if (hp) match(TK::RPAREN);
    return n;
}

/* D228/D300: `defined &NAME` / `exists &NAME` and the runtime-name forms
   `&{EXPR}` / `&$name` test a sub without calling it. Returns nullptr when
   the operand is not one of these. `exists` also counts a forward
   declaration (`sub NAME;`); the node's ival bit 2 marks it. */
NodePtr Parser::parseAmpSubTest(int line, bool hasParen, bool isExists) {
    /* D300: `defined &{EXPR}` / `defined &$name` / `defined &$code`
       test a sub by runtime name or code ref; they do not call it. */
    if (check(TK::AND) && pos_ + 1 < toks_.size() &&
        (toks_[pos_ + 1].kind == TK::LBRACE || toks_[pos_ + 1].kind == TK::SCALAR) &&
        !(pos_ + 2 < toks_.size() && toks_[pos_ + 1].kind == TK::SCALAR &&
          pos_ + 3 < toks_.size() && toks_[pos_ + 3].kind == TK::LPAREN)) {
        advance(); /* & */
        NodePtr inner;
        if (match(TK::LBRACE)) {
            inner = parseExpr();
            consume(TK::RBRACE, "}");
        } else {
            inner = parsePrimary();
        }
        if (!check(TK::LPAREN)) {
            auto ref = std::make_unique<Node>(); ref->kind = NK::RefSub;
            ref->left = std::move(inner); ref->line = line;
            auto n = std::make_unique<Node>(); n->kind = NK::DefinedFunc;
            n->sval = "sub"; n->left = std::move(ref); n->line = line;
            n->ival = isExists ? 2 : 0;
            if (hasParen) consume(TK::RPAREN, ")");
            return n;
        }
        /* `defined &{EXPR}(...)` calls: tests the call's result */
        auto call = std::make_unique<Node>(); call->kind = NK::CallCodeRef;
        call->sval = "amp"; call->left = std::move(inner); call->line = line;
        advance(); /* ( */
        while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
            call->args.push_back(parseAssign());
            if (!match(TK::COMMA)) break;
        }
        consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::DefinedFunc;
        n->left = std::move(call); n->line = line;
        if (hasParen) consume(TK::RPAREN, ")");
        return n;
    }
    if (check(TK::AND) && pos_ + 1 < toks_.size()) {
        const Token &id = toks_[pos_ + 1];
        bool identish = id.kind == TK::IDENT ||
            (!id.text.empty() &&
             (std::isalnum((unsigned char)id.text[0]) || id.text[0] == '_'));
        bool callParen = identish && pos_ + 2 < toks_.size() &&
                         toks_[pos_ + 2].kind == TK::LPAREN;
        if (identish && !callParen) {
            advance(); /* & */
            std::string nm = cur().text; advance();
            /* D300: an imported name exists (the import list was
               checked against the module's exports); ival marks it,
               which also covers natives that have no sub body. */
            bool imported = false;
            if (const std::string *q = resolveImport(nm)) { nm = *q; imported = true; }
            else if (nm.find("::") == std::string::npos) {
                if (currentPackage_.empty() || currentPackage_ == "main")
                    nm = "main::" + nm;
                else
                    nm = currentPackage_ + "::" + nm;
            }
            if (!imported && nativeDefined_ && nativeDefined_->count(nm))
                imported = true;   /* a native module's sub, or imported from one */
            auto n = std::make_unique<Node>(); n->kind = NK::DefinedFunc;
            n->sval = "sub"; n->name = nm; n->line = line;
            n->ival = (imported ? 1 : 0) | (isExists ? 2 : 0);
            if (hasParen) consume(TK::RPAREN, ")");
            return n;
        }
    }
    return nullptr;
}

NodePtr Parser::parsePrimary() {
    int line = cur().line;

    if (!inKeyContext_ && check(TK::KW_TIE))
        return parseTie(line);

    /* #11: `exec { $prog[0] } @prog` — the block names the program, the
       LIST is its argv (always the list form). sval "indirect", args[0]
       is the program (Dpkg::IPC). */
    if (!inKeyContext_ && check(TK::IDENT) && cur().text == "exec" &&
        (peek(1).kind == TK::LBRACE ||
         (peek(1).kind == TK::LPAREN && peek(2).kind == TK::LBRACE))) {
        advance();
        bool hp = match(TK::LPAREN);
        advance();   /* { */
        auto n = std::make_unique<Node>(); n->kind = NK::Call; n->line = line;
        n->name = "exec"; n->sval = "indirect";
        n->args.push_back(parseExpr());
        consume(TK::RBRACE, "}");
        if (!(hp && check(TK::RPAREN)) && !check(TK::SEMI) && !isModifier()) {
            n->args.push_back(parseListOpArg(hp));
            while (match(TK::COMMA)) {
                if ((hp && check(TK::RPAREN)) || check(TK::SEMI) || isModifier()) break;
                n->args.push_back(parseListOpArg(hp));
            }
        }
        if (hp) consume(TK::RPAREN, ")");
        return n;
    }

    /* `strict` / `warnings` are pragma keywords but are also usable as
       bareword/package identifiers in expression position — the classic
       case is `strict->unimport('hashpairs')` (encoding.pm line 137, inside
       a BEGIN block). In term position treat them as their package-name
       string, exactly like the IDENT handler (line ~6022), leaving any
       following ARROW for parsePostfix/parseSubscript to build the method
       call. `use strict` / `no strict` are handled at statement level
       (parseUseNoStmt) and are not affected here. */
    if (check(TK::KW_STRICT) || check(TK::KW_WARNINGS)) {
        std::string nm = cur().text; advance();
        return makeStr(nm, line);
    }

    /* D234: `my $r = require $file` — require is a term, not only a
       statement. `require => 1` stays a bareword key. */
    if (!inKeyContext_ && check(TK::KW_REQUIRE) &&
        !(pos_ + 1 < toks_.size() && toks_[pos_ + 1].kind == TK::FATARROW))
        return parseRequire(line);

    /* D179: `not` nested inside a tighter-binding expression, e.g.
       `$a && not $b` (found via a real /usr/bin/podebconf-report-po
       script: `if ($LANGUAGETEAM_ARG && defined $CALL && not
       $CALL_WITH_TRANSLATORS)`). `not` is normally only reachable at
       the very bottom of the precedence chain (parseLowNot(), below
       even assignment) — real Perl's `not` genuinely DOES have lower
       precedence than `&&`, but it's also a prefix operator that can
       appear wherever a term/operand is expected; when nothing follows
       its own operand for it to (loosely) absorb, `not $b` simply
       becomes the complete, self-contained operand `&&` needed,
       exactly as if it had been written `$a && (not $b)`. Without this
       check, `&&`'s right-operand parsing calls down through the
       chain to here and finds no case for a bare `not`, failing with
       "unexpected token 'not'". Skipped in hash-key context
       ($h{not} is the literal string key "not", matching every other
       keyword's existing behavior there) by simply not short-
       circuiting ahead of that check below. */
    if (!inKeyContext_ && check(TK::KW_NOT) &&
        !(pos_ + 1 < toks_.size() && toks_[pos_ + 1].kind == TK::FATARROW)) {
        advance();
        return makeUnary("!", parseLowNot(), line);
    }

    /* `local` in expression position — real Perl's `local` is a named
       unary usable wherever a term is expected, and its value is the
       value assigned to the target (Mojo::JSON's
       `die ... unless length(local $_ = shift);`). Parse the whole local
       statement through the existing statement path and wrap it in an
       UNSCOPED FlatBlock [stmt, value-readback]: the statement runs the
       save+assign (restoring on the enclosing block's exit, exactly like
       a statement-position `local` — a `do {}` Block would wrongly
       restore at the expression's end), and the readback (stmtValueExpr:
       a read of the target) yields the assigned value. `local => 1`
       stays a bareword hash key. */
    if (!inKeyContext_ && check(TK::KW_LOCAL) &&
        !(pos_ + 1 < toks_.size() && toks_[pos_ + 1].kind == TK::FATARROW)) {
        NodePtr lstmt = parseStmt();
        NodePtr value = lstmt ? stmtValueExpr(*lstmt, line) : nullptr;
        if (!value)
            throw std::runtime_error(parseErrPrefix(line) +
                                     "unexpected 'local' in expression position");
        auto fb = std::make_unique<Node>(); fb->kind = NK::FlatBlock; fb->line = line;
        fb->args.push_back(std::move(lstmt));
        fb->args.push_back(std::move(value));
        return fb;
    }

    /* D136 (part 2): inside a hash subscript key context ($h{all}),
       ANY bareword-ish token — keyword or identifier — is the string
       key, whatever follows (`my @a = @{ $r->{all} };` previously died
       "unexpected token '}'" because the inner {all} key's `all` fell
       into the KW_ALL builtin branch, which then demanded args and hit
       the closing brace). Real Perl: barewords are strings in key
       position, no exceptions.
       W23 refinement (verified directly against real Perl): that
       no-exceptions rule holds only when the key token stands alone
       before the closing brace/comma — `$h{all}`, `$h{keys}`,
       `$h{shift}` are string keys (even a keyword like `keys`, `shift`,
       `time` is the literal key there). But a BUILTIN keyword followed
       by an argument starter is a real call, not a key string:
       `$h{lc $k}` is lc($k) as the key, `map { $c{uc $_} = 1 }`
       keys on uc($_) — real Perl parses those as expressions
       (bareword-before-`}`/`,`/`;` is what makes it a string, plus the
       compile-time known-builtin exception). Plain IDENT followed by an
       arg starter (`$h{foo $x}`) still parses as a bareword sub call
       below via the normal path (parseBareCall), which is what real
       Perl does for a *known sub*; unknown barewords there are a real
       Perl compile error we can't model yet, so the previous
       string-fallback behavior stays for IDENT. */
    /* `$h{my $k = expr}` / `$h{our $k}` / `$h{my $k}` — a declaration as
       a hash key: real perl parses the declaration and uses its value as
       the key, declaring the variable in the enclosing scope (verified
       directly: `$h{my $k = "a"}` keys the hash and sets $k; `$h{my $k}`
       yields an undef key and declares $k). Found via Mojo::Home's
       `$INC{my $file = class_to_path $class}`. Without this the
       bareword auto-quote below swallows `my`/`our` as a string key
       ("expected } but got '$'"). Bare `$h{my}`/`$h{our}` (no sigil
       after) keep the string-key behavior — parseDeclExpr returns
       nullptr for them. */
    if (inKeyContext_ && (check(TK::KW_MY) || check(TK::KW_OUR)) &&
        (peek(1).kind == TK::SCALAR || peek(1).kind == TK::ARRAY ||
         peek(1).kind == TK::HASH))
        return parseDeclExpr();
    if (inKeyContext_ && !cur().text.empty() &&
        (cur().kind == TK::IDENT ||
         (cur().kind != TK::SCALAR && cur().kind != TK::ARRAY &&
           cur().kind != TK::HASH && cur().kind != TK::LBRACE &&
           cur().kind != TK::RBRACE && cur().kind != TK::LBRACKET &&
           cur().kind != TK::RBRACKET && cur().kind != TK::LPAREN &&
           cur().kind != TK::RPAREN && cur().kind != TK::SEMI &&
           cur().kind != TK::COMMA && cur().kind != TK::FATARROW &&
           cur().kind != TK::INT && cur().kind != TK::FLOAT &&
           cur().kind != TK::STRING && cur().kind != TK::REGEX &&
           cur().kind != TK::EOF_TOK))) {
        /* W23: a builtin keyword that is followed by something that can
           start an argument (anything but } , ; => EOF) is a call, not
           a string key. Fall through to the normal keyword dispatch by
           NOT taking the string-key shortcut here. */
        if (cur().kind != TK::IDENT && inKeyBuiltinFollowedByArg()) {
            /* fall through to keyword handling below */
        } else if (cur().kind == TK::IDENT && pos_ + 1 < toks_.size() &&
                   (toks_[pos_ + 1].kind == TK::LPAREN || toks_[pos_ + 1].kind == TK::ARROW ||
                    (toks_[pos_ + 1].kind == TK::COLON && pos_ + 2 < toks_.size() &&
                     toks_[pos_ + 2].kind == TK::COLON))) {
            /* D299b: `$h{f(...)}` / `$h{Class->m}` is an expression, not a key */
        } else if (cur().kind == TK::IDENT && pos_ + 1 < toks_.size() &&
                   bareCallArgStarts(toks_[pos_ + 1].kind) &&
                   (resolveImport(cur().text) != nullptr ||
                    declaredSubs_.count(cur().text) != 0 ||
                    declaredSubs_.count(currentPackage_ + "::" + cur().text) != 0 ||
                    declaredSubs_.count("main::" + cur().text) != 0 ||
                    /* recordNativeUse registers a native module's imported
                       names in g_nativeDefined as "Pkg::name" (NOT importMap
                       — Carp's croak is there, not in resolveImport), so a
                       native import is a known sub under the caller's
                       package too. */
                    (nativeDefined_ &&
                     (nativeDefined_->count(cur().text) != 0 ||
                      nativeDefined_->count(currentPackage_ + "::" + cur().text) != 0)))) {
            /* `$h{croak 'msg'}` / `$h{f $x}` — a KNOWN sub (imported via
               importMap, declared somewhere in the file, or native) followed
               by an argument starter is a call, exactly the non-key-context
               rule (parsePrimary's looksLikeBareCallArg branch; verified
               against real perl that `foo + 1` / `foo [1]` / `foo {a=>1}`
               after a known sub are calls, not binary/ref ops). Previously
               only LPAREN/ARROW/`::` fell through (D299b), so
               `croak 'Handle is closed'` in a key — Mojo::Reactor::Poll's
               `$self->{io}{fileno($handle) // croak 'Handle is closed'}` —
               became the string key "croak" and the argument was left over
               ("expected } but got 'Handle is closed'"). Unknown names keep
               the string-key fallback above (real Perl errors on those). */
        } else {
            std::string key = cur().text;
            advance();
            return litStr(key, line)   /* D299b: a `use utf8` bareword is characters */;
        }
    }
    /* D136 (part 1): bareword before a fat comma (=>) auto-quotes to a
       string literal — real Perl does this for EVERY bareword, including
       its own keywords (`all => 1`, `sub => 2`, `and => 3` all
       auto-quote; verified directly). The lexer classifies many of those
       as keyword tokens (KW_ALL, KW_SUB, ...), which previously fell into
       the builtin-keyword parse branches below and died as "unexpected
       token '=>'". Check before any keyword dispatch: any token that
       carries text and is not itself punctuation/delimiter/number/
       string/regex, when immediately followed by =>, is the string key
       (the surrounding list/hash loop then consumes the => itself as
       the pair separator — eating it here would strand the value). */
    if (!inKeyContext_ && !cur().text.empty() && pos_ + 1 < toks_.size() &&
        toks_[pos_ + 1].kind == TK::FATARROW &&
        cur().kind != TK::INT && cur().kind != TK::FLOAT &&
        cur().kind != TK::STRING && cur().kind != TK::REGEX &&
        cur().kind != TK::LPAREN && cur().kind != TK::LBRACKET &&
        cur().kind != TK::LBRACE && cur().kind != TK::SEMI &&
        cur().kind != TK::COMMA && cur().kind != TK::FATARROW &&
        cur().kind != TK::EOF_TOK && cur().kind != TK::RPAREN &&
        cur().kind != TK::RBRACKET && cur().kind != TK::RBRACE &&
        cur().kind != TK::SCALAR && cur().kind != TK::ARRAY &&
        cur().kind != TK::HASH && cur().kind != TK::AND &&
        cur().kind != TK::BACKSLASH && cur().kind != TK::STAR &&
        cur().kind != TK::PLUS && cur().kind != TK::MINUS &&
        cur().kind != TK::SLASH && cur().kind != TK::PERCENT &&
        cur().kind != TK::QUESTION && cur().kind != TK::COLON &&
        cur().kind != TK::TILDE && cur().kind != TK::CARET &&
        cur().kind != TK::NOT && cur().kind != TK::OR &&
        cur().kind != TK::LT && cur().kind != TK::GT &&
        cur().kind != TK::DOT && cur().kind != TK::DOTDOT &&
        cur().kind != TK::EQ && cur().kind != TK::NE &&
        /* KW_AND/KW_OR/KW_NOT also auto-quote before => (real Perl:
           {and => 3}, {or => 4}, {not => 5} are string keys — verified
           directly). In expression position these tokens never reach
           here as operators because => can only follow an operand. */
        cur().kind != TK::SPACESHIP &&
        cur().kind != TK::BACKTICK && cur().kind != TK::READLINE &&
        cur().kind != TK::FILETEST && cur().kind != TK::BIND &&
        cur().kind != TK::NBIND && cur().kind != TK::SUBST &&
        cur().kind != TK::TR && cur().kind != TK::PLUS_PLUS &&
        cur().kind != TK::MINUS_MINUS && cur().kind != TK::ASSIGN &&
        cur().kind != TK::QWORDS &&
        /* W23/D136-widening: the statement-keyword exclusions that used
           to be here (KW_MY/KW_SUB/KW_IF/... — ~30 KW_* kinds) are gone.
           Real Perl auto-quotes EVERY bareword before =>, including its
           own keywords — verified directly: {sub => 2}, {if => 3},
           {BEGIN => 17}, {keys => 7}, {time => 10} all produce string
           keys (a full 60-keyword sweep against real perl 5.44 shows
           no keyword that stays a keyword there). This check runs in
           parsePrimary (expression context) — statement-position `sub`
           etc. are dispatched by parseStmt long before reaching here,
           so the exclusions only ever broke {sub => 2}-shaped hash
           constructors (real Getopt::Long-style code uses
           `{sub => \&f}` rarely, but Exporter-style %EXPORT spec
           hashes do). The punctuation exclusions above stay: those
           tokens carry no bareword text. */
        1) {
        std::string key = cur().text;
        advance();          /* the bareword */
        return litStr(key, line)   /* D299b: a `use utf8` bareword is characters */;
    }

    /* D191: our/my as an assignment term (`our $a = our $b = 7`).
       After the fat-arrow autoquote above, so `our => 1` stays a string
       key. In hash-key context the declaration-as-key shapes
       (`$h{my $k = expr}`) were dispatched earlier in parsePrimary;
       bare `$h{our}`/`$h{my}` fall through to the string-key path
       because the sigil check in parseDeclExpr rejects them. */
    if (NodePtr decl = parseDeclExpr()) return decl;

    /* do { BLOCK } — block in expression context, returns last value */
    if (check(TK::KW_DO) && pos_ + 1 < toks_.size() && toks_[pos_+1].kind == TK::LBRACE) {
        advance(); /* consume 'do' */
        return parseBlock();
    }

    /* do { BLOCK } — block in expression context, returns last value */
    if (check(TK::KW_DO) && pos_ + 1 < toks_.size() && toks_[pos_+1].kind == TK::LBRACE) {
        advance(); /* consume 'do' */
        return parseBlock();
    }

    /* do EXPR — runtime file load/eval */
    if (check(TK::KW_DO)) {
        advance(); /* consume 'do' */
        auto n = std::make_unique<Node>();
        n->kind = NK::DoFile;
        n->line = line;
        n->left = parseExpr();
        return n;
    }

    /* undef  /  undef $var  /  undef @arr  /  undef %h
       Bare `undef` is the undef value. With an argument it is the
       named-unary that clears the target (real Perl: `undef $s` is
       not the same as `$s = undef` for arrays/hashes, and for scalars
       it is an lvalue undefine — pidigits.pl's `undef $s`). */
    if (check(TK::KW_UNDEF)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        /* Bare `undef` is the undef value whenever the next token cannot
           start a named-unary argument (`undef // t()`, `undef || 1`,
           `undef if 1`). `undef()` is also the value. */
        if (hasParen && check(TK::RPAREN)) {
            consume(TK::RPAREN, ")");
            auto n = std::make_unique<Node>(); n->kind = NK::UndefLit; n->line = line;
            return n;
        }
        if (!hasParen && !looksLikeBareCallArg()) {
            auto n = std::make_unique<Node>(); n->kind = NK::UndefLit; n->line = line;
            return n;
        }
        NodePtr inner = hasParen ? parseExpr() : parseShift();
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::UndefFunc;
        n->left = std::move(inner); n->line = line;
        return n;
    }

    if (check(TK::KW_WANTARRAY)) {
        advance();
        if (match(TK::LPAREN)) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::WantarrayFunc; n->line = line;
        return n;
    }
    if (check(TK::KW_CALLER)) {
        advance();
        auto n = std::make_unique<Node>(); n->kind = NK::CallerFunc; n->line = line;
        if (match(TK::LPAREN)) {
            if (!check(TK::RPAREN)) n->left = parseExpr(); /* optional level arg */
            consume(TK::RPAREN, ")");
        }
        return n;
    }

    /* integer literal */
    if (check(TK::INT)) {
        std::string text = cur().text; advance();
        try {
            long long v;
            if (text.size() > 2 && text[0] == '0' && (text[1] == 'b' || text[1] == 'B'))
                v = std::stoll(text.substr(2), nullptr, 2);   /* 0b binary (5.14+) */
            else
                v = std::stoll(text, nullptr, 0);
            return makeInt(v, line);
        } catch (...) {
            /* D78/D103: literal too large for long long (int64). Real Perl
               auto-promotes this to an exact UV first (if it fits
               0..UINT64_MAX — its own IV->UV literal range) and only
               falls to NV/double beyond that. D78 originally always fell
               straight to double here, losing exactness for any literal
               in that UV window that isn't a suspiciously-round number
               (D103's exact repro: `-9223372036854775808`, i.e. 2^63,
               printed in scientific notation instead of exact digits).
               Represented as an ordinary Call node (matching __FILE__'s
               pattern just above) intercepted by codegen's emitCall,
               which builds an unblessed auto-BigInt from the digit
               string directly — see perl_bigint_from_decstr_unblessed. */
            errno = 0;
            char *end = nullptr;
            unsigned long long uv = std::strtoull(text.c_str(), &end, 10);
            bool fitsUV = errno == 0 && end && *end == '\0';
            (void)uv;
            if (fitsUV) {
                auto n = std::make_unique<Node>(); n->kind = NK::Call;
                n->name = "__auto_bigint_lit"; n->sval = text; n->line = line;
                return n;
            }
            double v = std::stod(text);
            return makeFloat(v, line);
        }
    }
    /* float literal */
    if (check(TK::FLOAT)) {
        double v = std::stod(cur().text);
        advance(); return makeFloat(v, line);
    }
    /* string literal */
    if (check(TK::STRING)) {
        std::string raw = cur().text;
        bool wide = cur().wide;   /* D154: "\x{263A}" — a character string */
        advance();
        bool isDQ = !raw.empty() && raw[0] == '\x01';
        bool savedWide = strWide_;
        strWide_ = wide;
        NodePtr r;
        if (isDQ) r = parseStringInterp(raw.substr(1), line);
        else      r = litStr(raw, line);
        strWide_ = savedWide;
        return r;
    }

    /* qw(word list) — returns ArrayLit of string literals.
       The lexer keeps a backslash-escaped character as two bytes so the
       delimiter and whitespace scan stay balanced. Real qw drops that
       backslash (`qw/a\/b/` is the word a/b). */
    if (check(TK::QWORDS)) {
        std::string text = cur().text; advance();
        auto n = std::make_unique<Node>(); n->kind = NK::ArrayLit; n->line = line;
        std::istringstream iss(text);
        std::string word;
        while (iss >> word) {
            std::string out;
            for (size_t i = 0; i < word.size(); i++) {
                if (word[i] == '\\' && i + 1 < word.size()) out += word[++i];
                else out += word[i];
            }
            n->args.push_back(litStr(out, line));
        }
        return n;
    }

    /* backtick command `cmd` */
    if (check(TK::BACKTICK)) {
        std::string raw = cur().text; advance();
        bool isDQ = !raw.empty() && raw[0] == '\x01';
        NodePtr cmdExpr;
        if (isDQ) { raw = raw.substr(1); cmdExpr = parseStringInterp(raw, line); }
        else       cmdExpr = makeStr(raw, line);
        auto n = std::make_unique<Node>(); n->kind = NK::BacktickExpr;
        n->left = std::move(cmdExpr); n->line = line;
        return n;
    }

    /* file test: -e $file, -f $file, etc. */
    if (check(TK::FILETEST)) {
        std::string flag = cur().text; advance();
        bool hp = match(TK::LPAREN);
        NodePtr path;
        /* bare filetest (implicit $_) when the next token can't begin an
           operand: statement end, list/paren/brace end, or a logical
           operator (-d && ... / -d || ... / -d or die) */
        if (!check(TK::SEMI) && !check(TK::EOF_TOK) && !check(TK::RPAREN) &&
            !check(TK::RBRACE) && !check(TK::COMMA) && !check(TK::AND2) &&
            !check(TK::OR2) && !check(TK::KW_AND) && !check(TK::KW_OR) &&
            !check(TK::QUESTION)) {
            /* D165: `-t STDERR` (a bareword filehandle operand, no
               surrounding parens) — found via a real dpkg-preconfigure
               script. A bare IDENT not followed by '(' or '->' here is
               always a filehandle name (parsePostfix has no other use
               for a standalone bareword), same disambiguation
               parseFhArg already uses for close/eof's filehandle arg. */
            if (!hp && check(TK::IDENT) && peek(1).kind != TK::LPAREN && peek(1).kind != TK::ARROW) {
                auto t = std::make_unique<Node>(); t->kind = NK::Typeglob;
                t->name = cur().text; t->line = cur().line;
                advance();
                path = std::move(t);
            } else {
                path = hp ? parseExpr() : parsePostfix(); /* postfix-level: grabs $var, "str", $arr[i] */
            }
        }
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::FileTestOp;
        n->sval = flag; n->left = std::move(path); n->line = line;
        return n;
    }

    /* *{EXPR}{IO} — the deref-glob form of D177's *BAREWORD{IO}, on an
       arbitrary expression (typically a glob-ref like `\*STDOUT` or a
       lexical filehandle variable) rather than a literal bareword name.
       Scoped out at D177 time (no real script needed it); this codebase's
       typeglob model still has no general multi-slot glob representation,
       so (like D177) only the `{IO}` slot is recognized — the inner EXPR
       is kept as-is and resolved to a usable filehandle value at runtime
       (perl_resolve_glob_io: unwraps a scalar-ref to its target, passes
       an already-bare filehandle value through unchanged). */
    if (check(TK::STAR) && pos_ + 1 < toks_.size() && toks_[pos_+1].kind == TK::LBRACE) {
        advance(); advance(); /* * { */
        auto inner = parseExpr();
        consume(TK::RBRACE, "}");
        if (check(TK::LBRACE) && pos_ + 2 < toks_.size() &&
            toks_[pos_+1].kind == TK::IDENT && toks_[pos_+1].text == "IO" &&
            toks_[pos_+2].kind == TK::RBRACE) {
            advance(); advance(); advance(); /* { IO } */
            auto n = std::make_unique<Node>(); n->kind = NK::Typeglob;
            n->left = std::move(inner); n->line = line;
            return n;
        }
        /* D192: *{EXPR} without {IO} is a computed typeglob
           (`*{$n} = sub { ... }`, `*{$pkg.'::'.$f} = \&{$f}`). sval
           "dyn" distinguishes it from the {IO} form above, which also
           stores EXPR in left but leaves sval empty. */
        auto n = std::make_unique<Node>(); n->kind = NK::Typeglob;
        n->sval = "dyn"; n->left = std::move(inner); n->line = line;
        return n;
    }

    /* D192: *$name — computed typeglob on a scalar variable. */
    if (check(TK::STAR) && pos_ + 2 < toks_.size() &&
        toks_[pos_ + 1].kind == TK::SCALAR && toks_[pos_ + 2].kind == TK::IDENT) {
        advance(); /* * */
        advance(); /* $ */
        std::string nm = cur().text; advance();
        auto n = std::make_unique<Node>(); n->kind = NK::Typeglob;
        n->sval = "dyn"; n->left = makeScalar(nm, line); n->line = line;
        return n;
    }

    /* typeglob: *NAME at expression start. NAME may be any bareword,
        including a builtin that the lexer tokenizes as a keyword — e.g.
        `*read = _notAvailable("read")` in IO::Compress::Base.pm, where
        `read` is KW_READ. A leading `*` is unambiguously the typeglob
        operator in Perl (no other prefix meaning), so treating the
        following token as a glob name is always correct here; accept
        IDENT or any KW_* builtin keyword. */
    if (check(TK::STAR) && pos_ + 1 < toks_.size() &&
        (toks_[pos_ + 1].kind == TK::IDENT ||
         (toks_[pos_ + 1].kind >= TK::KW_MY &&
          toks_[pos_ + 1].kind <= TK::KW_WRITE))) {
        advance();
        auto n = std::make_unique<Node>(); n->kind = NK::Typeglob;
        n->name = cur().text; n->line = line; advance();
        /* D177: *NAME{IO} — the IO slot of a typeglob, most commonly
           used to pass a bareword filehandle like STDERR/STDOUT to a
           sub expecting a real filehandle value (`usage(*STDERR{IO});`
           — found verbatim, the identical idiom, in three separate
           real scripts across two surveys: /usr/bin/linux-version,
           /usr/lib/emacsen-common/emacs-package-remove,
           /usr/bin/linux-run-hooks). perlc's typeglob model already
           resolves a bare `*NAME` for a known glob/FH name directly to
           the underlying filehandle value (see emitExpr's
           `case NK::Typeglob`) — `{IO}` on a bareword filehandle name
           doesn't need to select anything different, so this is a
           pure parser-level no-op: consume and discard the `{IO}`
           subscript, keeping the exact same Typeglob node. Other
           typeglob slots (`{FORMAT}`, `{SCALAR}`, etc.) and `{IO}` on
           something that ISN'T already a recognized filehandle name
           remain out of scope — this codebase's typeglob model has no
           general "multiple named slots on one object" representation
           to select from. */
        if (check(TK::LBRACE) && pos_ + 2 < toks_.size() &&
            toks_[pos_+1].kind == TK::IDENT && toks_[pos_+1].text == "IO" &&
            toks_[pos_+2].kind == TK::RBRACE) {
            advance(); advance(); advance(); /* { IO } */
        }
        return n;
    }

    /* &NAME / &NAME() — sub call that bypasses prototype */
    /* &NAME / &NAME() — sub call that bypasses prototype. NAME may be
       spelled with any bareword-like token, including lexer keywords
       (`&delete($x)` calling a user sub named delete, the idiom in real
       pptpsetup) — the earlier check only accepted TK::IDENT. */
    if (check(TK::AND) && pos_ + 1 < toks_.size() &&
        (toks_[pos_+1].kind == TK::IDENT ||
         (!toks_[pos_+1].text.empty() &&
          (isalnum((unsigned char)toks_[pos_+1].text[0]) ||
           toks_[pos_+1].text[0] == '_')))) {
        advance();
        std::string nm = cur().text; advance();
        if (const std::string *q = resolveImport(nm)) nm = *q;
        auto n = std::make_unique<Node>(); n->kind = NK::Call;
        n->name = nm; n->line = line; n->ival = 2; /* bypass prototype */
        if (check(TK::LPAREN)) {
            advance();
            while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
                n->args.push_back(parseExpr());
                if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
            }
            consume(TK::RPAREN, ")");
        } else {
            n->args.push_back(currentArgsNode(line));   /* D299: `&NAME;` gets the current @_ */
        }
        return n;
    }

    /* backslash: reference-taking  \$x  \@arr  \%h  \&sub */
    if (check(TK::BACKSLASH)) {
        advance();
        if (check(TK::SCALAR)) {
            advance();
            /* D368: \${EXPR} — a ref to a symbolically-dereferenced scalar
               (Safe.pm's `share_from`). A `{` immediately after the `$` means
               this is \${...}: a SymbolicDeref (W22) wrapped in a RefScalar,
               NOT a \$bareword name. */
            if (check(TK::LBRACE)) {
                advance();                        /* { */
                auto inner = parseExpr();
                consume(TK::RBRACE, "}");
                auto sd = std::make_unique<Node>(); sd->kind = NK::SymbolicDeref;
                sd->left = std::move(inner); sd->line = line;
                auto n = std::make_unique<Node>(); n->kind = NK::RefScalar;
                n->left = std::move(sd); n->line = line;
                return n;
            }
            std::string nm = cur().text; advance();
            auto n = std::make_unique<Node>(); n->kind = NK::RefScalar;
            n->left = makeScalar(nm, line); n->line = line;
            /* W22: subscripts following the ref'd variable bind tighter
               than `\` (real Perl: ref of the ELEMENT / the hash value).
               - `\$name->[idx]` (explicit ->): the ref'd $name is a
                 SCALAR holding a ref; the read is ArrowDeref($name, idx).
                 RefScalar wraps it: RefScalar(ArrowDeref(name, idx)) —
                 codegen refs the element PV read.
               - `\$arr[idx]` / `\$h{key}` (adjacent, no ->): the ref'd
                 name is an ARRAY/HASH; the read is ArrayElem/HashElem.
                 parseSubscript(ScalarVar, [/{) already produces exactly
                 ArrowDeref for [ and HashElem for { — but for the [
                 case with an ARRAY base it must be ArrayElem, which
                 parsePostfix's own $arr[idx] path does (parsePrimary's
                 LBRACKET branch). So: run parseSubscript only for the
                 explicit-arrow form; for adjacent [/{ build the
                 element-read via a recursive parsePostfix on a synthetic
                 `$name` token stream? Too heavy — instead build the node
                 directly here. */
            if (check(TK::ARROW)) {
                n->left = parseSubscript(std::move(n->left), line);
                return n;
            }
            if (check(TK::LBRACKET)) {
                advance();
                auto idx = parseExpr();
                consume(TK::RBRACKET, "]");
                /* $arr[idx] element read — NK::ArrayElem (name=arr) */
                auto ae = std::make_unique<Node>();
                ae->kind = NK::ArrayElem;
                ae->name = nm; ae->left = std::move(idx); ae->line = line;
                n->left = std::move(ae);
                return n;
            }
            if (check(TK::LBRACE)) {
                advance();
                auto key = parseHashKeySingle();
                consume(TK::RBRACE, "}");
                /* $h{key} element read — NK::HashElem (name=h) */
                auto he = std::make_unique<Node>();
                he->kind = NK::HashElem;
                he->name = nm; he->left = std::move(key); he->line = line;
                n->left = std::move(he);
                return n;
            }
            return n;
        }
        if (check(TK::ARRAY)) {
            advance();
            /* D368: \@{EXPR} / \@scalar — a symbolic ARRAY reference (the
               array twin of D367's \%{EXPR}). The name is a runtime value,
               so handle it before reading cur().text as a bareword: that
               grabbed `{` (leaving EXPR dangling — a parse error) or the `$`
               sigil (a silently-empty ref). */
            if (check(TK::SCALAR) || check(TK::LBRACE)) {
                NodePtr inner;
                if (check(TK::SCALAR)) {
                    inner = parsePrimary();              /* $n */
                } else {
                    advance();                            /* { */
                    inner = parseExpr();
                    consume(TK::RBRACE, "}");
                }
                auto n = std::make_unique<Node>(); n->kind = NK::RefArray;
                n->left = std::move(inner); n->line = line;   /* left set = symbolic */
                return n;
            }
            std::string nm = cur().text; advance();
            auto n = std::make_unique<Node>(); n->kind = NK::RefArray;
            n->name = nm; n->line = line;
            return n;
        }
        if (check(TK::HASH)) {
            advance();
            /* D367: \%$scalar / \%{EXPR} — a symbolic hash reference. The name
               is a runtime value, so it must be handled BEFORE reading
               cur().text as a bareword name: for `\%$n` that grabbed the `$`
               sigil as the name and left `n` dangling (a parse error in
               call-arg position — CPAN::Distribution/B.pm's `\%$fullname` —
               and a silently-empty ref in assignment). */
            if (check(TK::SCALAR) || check(TK::LBRACE)) {
                NodePtr inner;
                if (check(TK::SCALAR)) {
                    inner = parsePrimary();              /* $n */
                } else {
                    advance();                            /* { */
                    inner = parseExpr();
                    consume(TK::RBRACE, "}");
                }
                auto n = std::make_unique<Node>(); n->kind = NK::RefHash;
                n->left = std::move(inner); n->line = line;   /* left set = symbolic */
                return n;
            }
            std::string nm = cur().text; advance();
            auto n = std::make_unique<Node>(); n->kind = NK::RefHash;
            n->name = nm; n->line = line;
            return n;
        }
        if (check(TK::AND)) {
            advance();
            /* D192: \&{EXPR} — code ref looked up by a runtime name
               (`*{$n} = \&{$f}`). Must be checked before reading an
               IDENT, or `{` would be consumed as the sub's name. */
            if (check(TK::LBRACE)) {
                advance();
                auto inner = parseExpr();
                consume(TK::RBRACE, "}");
                auto n = std::make_unique<Node>(); n->kind = NK::RefSub;
                n->left = std::move(inner); n->line = line;
                return n;
            }
            /* \&$name — a code ref looked up by the name in $name (same
               runtime lookup as \&{$name}). Reading cur().text took
               the `$` as the sub name and left `name` behind. */
            if (check(TK::SCALAR)) {
                auto inner = parsePrimary();
                auto n = std::make_unique<Node>(); n->kind = NK::RefSub;
                n->left = std::move(inner); n->line = line;
                return n;
            }
            std::string nm = cur().text; advance();
            /* D300: \&Pkg::name / \&name of an imported sub */
            if (const std::string *q = resolveImport(nm)) nm = *q;
            noteNativeRef(nm);   /* D301 */
            /* D302: `\&name->(...)` is `\(&name->(...))` in perl: call
               name with the current @_, apply the arrow chain to the
               result, and take a reference to that */
            if (check(TK::ARROW)) {
                auto call = std::make_unique<Node>(); call->kind = NK::Call;
                call->name = nm; call->line = line; call->ival = 2;
                call->args.push_back(currentArgsNode(line));
                auto r = std::make_unique<Node>(); r->kind = NK::RefScalar;
                r->left = parseSubscript(std::move(call), line); r->line = line;
                return r;
            }
            auto n = std::make_unique<Node>(); n->kind = NK::RefSub;
            n->name = nm; n->line = line;
            return n;
        }
        /* \(expr) — ref to expr value, treat as RefScalar of expr.
           W22: parse at postfix level (not parsePrimary) so the postfix
           subscript chain stays attached to the INNER expression —
           `\$ar->[1]` is a ref to the ELEMENT (real Perl: `\` binds
           looser than `->`), not a ref of the ref. parsePrimary would
           stop the chain at the ArrowDeref... actually parsePrimary does
           NOT consume subscripts (parsePostfix does), so the subscript
           after the RefScalar was silently DROPPED by parsePostfix's
           isSubscriptable check (RefScalar isn't subscriptable) and the
           `[1]` attached at the outer statement level instead. */
        auto inner = parsePostfix();
        auto n = std::make_unique<Node>(); n->kind = NK::RefScalar;
        n->left = std::move(inner); n->line = line;
        return n;
    }

    /* eval { BLOCK } or eval EXPR (string eval) */
    if (check(TK::KW_EVAL)) {
        advance();
        if (check(TK::LBRACE)) {
            consume(TK::LBRACE, "{");
            NodeList stmts;
            while (!check(TK::RBRACE) && !check(TK::EOF_TOK))
                stmts.push_back(parseStmt());
            consume(TK::RBRACE, "}");
            auto n = std::make_unique<Node>(); n->kind = NK::EvalBlock; n->line = line;
            n->body = makeBlock(std::move(stmts), line);
            return n;
        }
        /* eval EXPR — named unary (same precedence as defined): tighter
           than ==/eq/?:, so `eval("1+2")==3` is `(eval "1+2") == 3`. */
        bool hp = match(TK::LPAREN);
        NodePtr expr;
        if (hp) {
            expr = parseExpr();
            consume(TK::RPAREN, ")");
        } else {
            expr = parseShift();
        }
        auto n = std::make_unique<Node>(); n->kind = NK::Call;
        n->name = "eval"; n->args.push_back(std::move(expr)); n->line = line;
        return n;
    }

    /* anonymous sub: sub { BLOCK } or sub (PROTO|SIG) { BLOCK } */
    if (check(TK::KW_SUB) && pos_ + 1 < toks_.size() &&
        (toks_[pos_+1].kind == TK::LBRACE || toks_[pos_+1].kind == TK::LPAREN)) {
        advance(); /* consume 'sub' */
        std::string proto;
        NodePtr sigPrefix;
        if (check(TK::LPAREN)) {
            if (looksLikeSignature()) sigPrefix = parseSignaturePrefix(line);
            else proto = parsePrototype();
        }
        return parseAnonSubBody(line, proto, std::move(sigPrefix));
    }

    /* anonymous array ref:  [list] */
    if (check(TK::LBRACKET)) {
        advance();
        NodeList elems;
        while (!check(TK::RBRACKET) && !check(TK::EOF_TOK)) {
            elems.push_back(parseExpr());
            if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
        }
        consume(TK::RBRACKET, "]");
        auto n = std::make_unique<Node>(); n->kind = NK::AnonArray;
        n->args = std::move(elems); n->line = line;
        return n;
    }

    /* scalar variable: $name  or  $$ref (scalar deref) */
    if (check(TK::SCALAR)) {
        /* $#arr — last index (scalar(@arr) - 1). A bare '#' marker (no
           name) is the indirect form #$ref / $#{$ref}: "last index of an
           array reference". The lexer emits a bare '#' token for those
           (a '#' after '$' is otherwise a comment), so it must not be
           swallowed here. Same ScalarFunc shape as scalar(@$ref) minus 1. */
        if (!cur().text.empty() && cur().text[0] == '#') {
            std::string arrname = cur().text.substr(1);
            advance();
            if (arrname.empty()) {
                NodePtr deref = nullptr;
                if (check(TK::LBRACE)) {            /* $#{$ref} */
                    advance();
                    auto inner = parseExpr();
                    consume(TK::RBRACE, "}");
                    deref = std::make_unique<Node>(); deref->kind = NK::DerefArray;
                    deref->left = std::move(inner); deref->line = line;
                } else if (check(TK::SCALAR)) {     /* #$ref */
                    advance();
                    std::string nm = cur().text; advance();
                    deref = std::make_unique<Node>(); deref->kind = NK::DerefArray;
                    deref->left = makeScalar(nm, line); deref->line = line;
                } else {
                    throw std::runtime_error(std::string(parseErrPrefix(line))
                        + "expected an array reference after '#'");
                }
                auto scNode = std::make_unique<Node>();
                scNode->kind = NK::ScalarFunc; scNode->line = line;
                scNode->left = std::move(deref);
                return makeBin("-", std::move(scNode), makeInt(1, line), line);
            }
            auto scNode = std::make_unique<Node>();
            scNode->kind = NK::ScalarFunc; scNode->name = arrname; scNode->line = line;
            return makeBin("-", std::move(scNode), makeInt(1, line), line);
        }
        /* $^O and similar control variables — text encodes "^...". The lexer
           folds the brace-form control scalars (${^ENCODING}, ${^E_NCODING},
           ${^GLOBAL_PERIOD}) into a single SCALAR token whose text is the
           full "^NAME" (size > 2); $^O/$^V are size 2. Handle both: the O/V
           spellings stay numeric (GetpidFunc), everything else is a plain
           ScalarVar with the full caret-name (codegen reads it as undef, which
           is exactly what these deprecated/lexical scalars are in modern Perl). */
        if (cur().text.size() >= 2 && cur().text[0] == '^') {
            std::string full = cur().text;
            advance();
            if (full.size() == 2) {
                char ctrl = full[1];
                if (ctrl == 'O') {
                    auto n = std::make_unique<Node>(); n->kind = NK::GetpidFunc;
                    n->sval = "osname"; n->line = line; return n;
                }
                if (ctrl == 'V') {
                    auto n = std::make_unique<Node>(); n->kind = NK::GetpidFunc;
                    n->sval = "perl_version"; n->line = line; return n;
                }
            }
            return makeScalar(full, line);
        }
        /* $+ — named-capture hash (single-token: SCALAR text="+") */
        if (cur().text == "+") {
            advance();
            if (check(TK::LBRACE)) {
                advance();
                auto key = parseHashKeySingle();
                consume(TK::RBRACE, "}");
                auto n = std::make_unique<Node>();
                n->kind = NK::HashElem; n->name = "+";
                n->left = std::move(key); n->line = line;
                return n;
            }
            return makeScalar("+", line);
        }
        /* D175: $] — oldstyle decimal Perl version (single-token:
           SCALAR text="]", mirroring $+'s identical convention —
           must be checked here, BEFORE the generic `advance(); skip
           $` below, since there is no separate following token to
           read a name from for this single-token form). */
        if (cur().text == "]") {
            advance();
            return makeScalar("]", line);
        }
        if (cur().text == "|") {   /* D299f: $| (single token) */
            advance();
            return makeScalar("|", line);
        }
        if (cur().text == "\"") {  /* D365: $" (single token) — input field
                                       separator; without this the fused SCALAR
                                       falls to the two-token `skip $` path. */
            advance();
            return makeScalar("\"", line);
        }
        if (cur().text == ")" || cur().text == "(" || cur().text == "<" || cur().text == ">") {   /* #11: $) $( $< $> */
            std::string v = cur().text;
            advance();
            return makeScalar(v, line);
        }
        if (cur().text.size() == 1 && strchr("~^%=-:", cur().text[0])) {   /* D299h */
            std::string v = cur().text;
            advance();
            return makeScalar(v, line);
        }
        advance(); /* skip $ */
        /* $@ — eval error variable */
        if (check(TK::ARRAY) && cur().text == "@") {
            advance();
            auto n = std::make_unique<Node>(); n->kind = NK::DollarAt; n->line = line;
            return n;
        }
        /* $! — errno string */
        if (check(TK::NOT)) {
            advance();
            return makeScalar("!", line);
        }
        /* $/ — input record separator */
        if (check(TK::SLASH)) {
            advance();
            return makeScalar("/", line);
        }
        /* $. — line number */
        if (check(TK::DOT)) {
            advance();
            return makeScalar(".", line);
        }
        /* $, — output field separator */
        if (check(TK::COMMA)) {
            advance();
            return makeScalar(",", line);
        }
        /* $\ — output record separator */
        if (check(TK::BACKSLASH)) {
            advance();
            return makeScalar("\\", line);
        }
        /* $? — last wait/system status word */
        if (check(TK::QUESTION)) {
            advance();
            return makeScalar("?", line);
        }
        /* $& — last match string */
        if (check(TK::AND)) {
            advance();
            return makeScalar("&", line);
        }
        /* $1, $2, ... capture variables; $0 = program name */
        if (check(TK::INT)) {
            long long n = std::stoll(cur().text); advance();
            if (n == 0) {
                /* $0 = program name: treat as scalar variable "0" */
                return makeScalar("0", line);
            }
            auto node = std::make_unique<Node>(); node->kind = NK::CaptureVar;
            node->ival = n; node->line = line;
            return node;
        }
        /* W22: ${ EXPR } — symbolic scalar dereference by computed name
           (Getopt/Std.pm's `${"opt_$first"} = 1;`). Real Perl: a BLOCK
           after `$` is a symbolic reference — the block's string value
           names the (global) variable to deref-read/deref-write. When
           the block's expression is a runtime value this needs the
           process glob registry (D110's machinery, perl_glob_get_scalar)
           — codegen case NK::SymbolicDeref does both read and lvalue
           write. Only the `${ EXPR }` form is handled here; the
           already-working `@{ EXPR }` / `%{ EXPR }` block derefs are
           untouched. */
        if (check(TK::LBRACE)) {
            advance();
            auto inner = parseExpr();
            consume(TK::RBRACE, "}");
            auto n = std::make_unique<Node>();
            n->kind = NK::SymbolicDeref;
            n->left = std::move(inner); n->line = line;
            return n;
        }
        /* $$ — process ID, or one or more scalar derefs.
           Each '$' is its own SCALAR token, then the name. `$$it` is
           one deref. `$$$it` is two (`${${$it}}`) — Pod::Simple::TiedOutFH
           writes through `$$$it .= $x`. A run of '$' with no name is
           the pid (`$$`); extra '$' tokens stay for the next term. */
        if (check(TK::SCALAR) && cur().text == "$") {
            size_t mark = pos_;
            int extra = 0;
            while (check(TK::SCALAR) && cur().text == "$") {
                advance();
                extra++;
            }
            const std::string &nxt = cur().text;
            bool isIdent = !nxt.empty() &&
                (isalpha((unsigned char)nxt[0]) || nxt[0] == '_');
            if (!isIdent) {
                pos_ = mark;
                advance(); /* the one '$' that makes $$ */
                auto n = std::make_unique<Node>();
                n->kind = NK::GetpidFunc; n->line = line;
                return n;
            }
            std::string nm = cur().text; advance();
            NodePtr base = makeScalar(nm, line);
            for (int i = 0; i < extra; i++) {
                auto d = std::make_unique<Node>();
                d->kind = NK::DerefScalar;
                d->left = std::move(base);
                d->line = line;
                base = std::move(d);
            }
            return base;
        }
        std::string nm = cur().text; advance();
        auto sv = makeScalar(nm, line);
        if (nm == "+" && check(TK::LBRACE)) {
          advance();
          auto key = parseHashKeySingle();
          consume(TK::RBRACE, "}");
          auto n = std::make_unique<Node>();
          n->kind = NK::HashElem;
          n->name = "+";
          n->left = std::move(key);
          n->line = line;
          return std::move(n);
        }
        /* $arr[idx] */
        if (check(TK::LBRACKET)) {
            advance();
            auto idx = parseExpr();
            consume(TK::RBRACKET, "]");
            auto n = std::make_unique<Node>(); n->kind = NK::ArrayElem;
            n->name = nm; n->left = std::move(idx); n->line = line;
            return n;
        }
        /* $hash{key} */
        if (check(TK::LBRACE)) {
            advance();
            auto key = parseHashKeySingle();
            consume(TK::RBRACE, "}");
            auto n = std::make_unique<Node>(); n->kind = NK::HashElem;
            n->name = nm; n->left = std::move(key); n->line = line;
            return n;
        }
        return sv;
    }

    /* scalar(@arr) / scalar keys %h / scalar values %h / scalar EXPR */
    if (check(TK::KW_SCALAR)) {
        advance();
        /* scalar keys %h  or  scalar values %h — no parens required */
        if (check(TK::KW_KEYS) || check(TK::KW_VALUES)) {
            bool isKeys = check(TK::KW_KEYS); advance();
            bool hasParen = match(TK::LPAREN);
            consume(TK::HASH, "%");
            auto n = std::make_unique<Node>();
            n->kind = isKeys ? NK::KeysFunc : NK::ValuesFunc;
            n->sval = "scalar"; n->line = line;
            /* %{EXPR} / %$ref: left is the reference, as for `keys %$h`. */
            if (check(TK::LBRACE)) {
                advance();
                n->left = parseExpr();
                consume(TK::RBRACE, "}");
            } else if (check(TK::SCALAR)) {
                advance();
                n->left = makeScalar(cur().text, line);
                advance();
            } else {
                n->name = cur().text; advance();
            }
            if (hasParen) consume(TK::RPAREN, ")");
            return n;
        }
        /* scalar @arr / scalar(@arr) / scalar @{expr} / scalar @$ref */
        {
            bool hasParen = false;
            bool isArr = check(TK::ARRAY);
            bool isArrParen = !isArr && check(TK::LPAREN) &&
                              pos_ + 1 < toks_.size() && toks_[pos_+1].kind == TK::ARRAY;
            if (isArr || isArrParen) {
                hasParen = isArrParen && match(TK::LPAREN);
                consume(TK::ARRAY, "@");
                if (check(TK::LBRACE)) {           /* @{expr} */
                    advance();
                    auto inner = parseExpr();
                    consume(TK::RBRACE, "}");
                    if (hasParen) consume(TK::RPAREN, ")");
                    /* wrap in DerefArray and return as ScalarFunc-equivalent */
                    auto deref = std::make_unique<Node>(); deref->kind = NK::DerefArray;
                    deref->left = std::move(inner); deref->line = line;
                    /* scalar of a deref: emit DerefArray then take length */
                    auto sc = std::make_unique<Node>(); sc->kind = NK::ScalarFunc;
                    sc->left = std::move(deref); sc->line = line;
                    return sc;
                } else if (check(TK::SCALAR)) {    /* @$ref */
                    advance();
                    std::string nm = cur().text; advance();
                    if (hasParen) consume(TK::RPAREN, ")");
                    auto ref = makeScalar(nm, line);
                    auto deref = std::make_unique<Node>(); deref->kind = NK::DerefArray;
                    deref->left = std::move(ref); deref->line = line;
                    auto sc = std::make_unique<Node>(); sc->kind = NK::ScalarFunc;
                    sc->left = std::move(deref); sc->line = line;
                    return sc;
                } else {                           /* @name */
                    std::string nm = cur().text; advance();
                    if (hasParen) consume(TK::RPAREN, ")");
                    auto n = std::make_unique<Node>(); n->kind = NK::ScalarFunc;
                    n->name = nm; n->line = line;
                    return n;
                }
            }
        }
        /* scalar EXPR — evaluate EXPR in scalar context. #11: the operand
           includes its `->method` / subscript chain (`scalar $p->failed`) */
        auto inner = parsePostfix();
        /* scalar(f()) parses as a one-element paren list around the call */
        while (inner && inner->kind == NK::ArrayLit && inner->args.size() == 1 &&
               inner->args[0] &&
               (inner->args[0]->kind == NK::Call || inner->args[0]->kind == NK::MethodCall ||
                inner->args[0]->kind == NK::CallCodeRef))
            inner = std::move(inner->args[0]);
        /* A call keeps its own sval (the prototype) and gets an explicit
           scalar-context wrapper: stamping "scalar_ctx" on it was ignored
           in list position, so `(k => scalar(f()))` called f in list
           context. Builtins that read the stamp keep it. */
        if (inner && (inner->kind == NK::Call || inner->kind == NK::MethodCall ||
                      inner->kind == NK::CallCodeRef)) {
            auto sc = std::make_unique<Node>(); sc->kind = NK::ScalarFunc;
            sc->sval = "expr"; sc->left = std::move(inner); sc->line = line;
            return sc;
        }
        /* D299: `scalar(EXPR)`: the parens are grouping. A list-context
           consumer (`return scalar(keys %h)`) saw the one-element paren
           list and spread it. Builtins that read the stamp keep it; the
           rest are wrapped in a scalar-context node (stamping every kind
           clobbered a string's value or an operator). */
        while (inner && inner->kind == NK::ArrayLit && inner->args.size() == 1 &&
               inner->args[0] && inner->args[0]->kind != NK::ArrayVar)
            inner = std::move(inner->args[0]);
        if (!inner) return inner;
        if (inner->kind == NK::ReverseFunc || inner->kind == NK::LocaltimeFunc ||
            inner->kind == NK::GmtimeFunc || inner->kind == NK::Block) {
            inner->sval = "scalar_ctx";
            return inner;
        }
        if (inner->kind == NK::ArrayLit) {   /* scalar(LIST): the comma operator */
            inner->sval = "scalar_ctx";
            return inner;
        }
        auto sc = std::make_unique<Node>(); sc->kind = NK::ScalarFunc;
        sc->sval = "expr"; sc->left = std::move(inner); sc->line = line;
        return sc;
    }

    if (check(TK::ARRAY)) {
        advance(); /* skip @ */
        /* @{EXPR} — deref or hash/array ref slice */
        if (check(TK::LBRACE)) {
            advance();
            auto inner = parseExpr();
            consume(TK::RBRACE, "}");
            /* @{$href}{keys} — hash ref slice */
            if (check(TK::LBRACE)) {
                advance();
                auto n = std::make_unique<Node>(); n->kind = NK::HashSlice; n->line = line;
                n->left = std::move(inner); /* ref expr stored in left */
                while (!check(TK::RBRACE) && !check(TK::EOF_TOK)) {
                    /* D137: a qw(...) list as the key spec spreads into
                       individual string keys — real Perl does this
                       (@h{qw(a b)} is exactly @h{('a','b')}); previously
                       the single QWORDS token was parsed as one element,
                       which codegen turned into one undef key lookup, so
                       multi-key qw slices silently came back empty. */
                    if (check(TK::QWORDS)) {
                        std::istringstream ss(cur().text);
                        std::string w;
                        while (ss >> w) n->args.push_back(makeStr(w, line));
                        advance();
                    } else {
                        n->args.push_back(parseExpr());
                    }
                    if (!match(TK::COMMA)) break;
                }
                consume(TK::RBRACE, "}");
                return n;
            }
            /* @{$aref}[indices] — array ref slice */
            if (check(TK::LBRACKET)) {
                advance();
                auto n = std::make_unique<Node>(); n->kind = NK::ArraySlice; n->line = line;
                n->left = std::move(inner);
                while (!check(TK::RBRACKET) && !check(TK::EOF_TOK)) {
                    if (check(TK::QWORDS)) {
                        std::istringstream ss(cur().text);
                        std::string w;
                        while (ss >> w) n->args.push_back(makeStr(w, line));
                        advance();
                    } else {
                        n->args.push_back(parseExpr());
                    }
                    if (!match(TK::COMMA)) break;
                }
                consume(TK::RBRACKET, "]");
                return n;
            }
            auto n = std::make_unique<Node>(); n->kind = NK::DerefArray;
            n->left = std::move(inner); n->line = line;
            return n;
        }
        /* @$ref — array deref (or slice if followed by {/[) */
        if (check(TK::SCALAR)) {
            advance();
            std::string nm = cur().text; advance();
            auto refExpr = makeScalar(nm, line);
            if (check(TK::LBRACE)) { /* @$href{keys} — hash ref slice */
                advance();
                auto n = std::make_unique<Node>(); n->kind = NK::HashSlice; n->line = line;
                n->left = std::move(refExpr);
                inKeyContext_ = true;
                while (!check(TK::RBRACE) && !check(TK::EOF_TOK)) {
                    /* D137: qw(...) as the key spec spreads into
                       individual string keys (real Perl:
                       @$href{qw(a b)} is @$href{('a','b')}). */
                    if (check(TK::QWORDS)) {
                        std::istringstream ss(cur().text);
                        std::string w;
                        while (ss >> w) n->args.push_back(makeStr(w, line));
                        advance();
                    } else {
                        n->args.push_back(parseExpr());
                    }
                    if (!match(TK::COMMA)) break;
                }
                inKeyContext_ = false;
                consume(TK::RBRACE, "}");
                return n;
            }
            if (check(TK::LBRACKET)) { /* @$aref[indices] — array ref slice */
                advance();
                auto n = std::make_unique<Node>(); n->kind = NK::ArraySlice; n->line = line;
                n->left = std::move(refExpr);
                while (!check(TK::RBRACKET) && !check(TK::EOF_TOK)) {
                    if (check(TK::QWORDS)) {
                        std::istringstream ss(cur().text);
                        std::string w;
                        while (ss >> w) n->args.push_back(makeStr(w, line));
                        advance();
                    } else {
                        n->args.push_back(parseExpr());
                    }
                    if (!match(TK::COMMA)) break;
                }
                consume(TK::RBRACKET, "]");
                return n;
            }
            auto n = std::make_unique<Node>(); n->kind = NK::DerefArray;
            n->left = std::move(refExpr); n->line = line;
            return n;
        }
        std::string nm = cur().text; advance();
        /* @arr[0,1,2] — array slice */
        if (check(TK::LBRACKET)) {
            advance();
            auto n = std::make_unique<Node>(); n->kind = NK::ArraySlice; n->name = nm; n->line = line;
            while (!check(TK::RBRACKET) && !check(TK::EOF_TOK)) {
                n->args.push_back(parseExpr());
                if (!match(TK::COMMA)) break;
            }
            consume(TK::RBRACKET, "]");
            return n;
        }
        /* @hash{'a','b'} — hash slice (or qw key list) */
        if (check(TK::LBRACE)) {
            advance();
            auto n = std::make_unique<Node>(); n->kind = NK::HashSlice; n->name = nm; n->line = line;
            inKeyContext_ = true;
            while (!check(TK::RBRACE) && !check(TK::EOF_TOK)) {
                /* D137: qw(...) key spec spreads into individual string
                   keys, exactly like the @h{qw(a b)} = @h{('a','b')}
                   equivalence real Perl defines. */
                if (check(TK::QWORDS)) {
                    std::istringstream ss(cur().text);
                    std::string w;
                    while (ss >> w) n->args.push_back(makeStr(w, line));
                    advance();
                } else {
                    n->args.push_back(parseExpr());
                }
                if (!match(TK::COMMA)) break;
            }
            inKeyContext_ = false;
            consume(TK::RBRACE, "}");
            return n;
        }
        auto n = std::make_unique<Node>(); n->kind = NK::ArrayVar;
        n->name = nm; n->line = line;
        return n;
    }

    /* %hash variable  or  %$ref  or  %{expr} */
    if (check(TK::HASH)) {
        advance(); /* skip % */
        if (check(TK::LBRACE)) {
            advance();
            auto n = std::make_unique<Node>(); n->kind = NK::DerefHash;
            n->left = parseExpr(); n->line = line;
            consume(TK::RBRACE, "}");
            return n;
        }
        if (check(TK::SCALAR)) {
            advance();
            std::string nm = cur().text; advance();
            auto n = std::make_unique<Node>(); n->kind = NK::DerefHash;
            n->left = makeScalar(nm, line); n->line = line;
            return n;
        }
        std::string nm = cur().text; advance();
        auto n = std::make_unique<Node>(); n->kind = NK::HashVar;
        n->name = nm; n->line = line;
        return n;
    }

    /* bless($ref [, $class])  or  bless $ref, $class */
    if (check(TK::KW_BLESS)) {
        advance();
        bool hp = match(TK::LPAREN);
        NodePtr ref = parseExpr();
        NodePtr cls;
        if (match(TK::COMMA) || match(TK::FATARROW)) cls = parseExpr();   /* #11: `bless \%h => $class` */
        if (hp) consume(TK::RPAREN, ")");
        if (!cls) cls = makeStr(currentPackage_, line);
        auto n = std::make_unique<Node>(); n->kind = NK::BlessFunc; n->line = line;
        n->left = std::move(ref); n->right = std::move(cls);
        return n;
    }

    /* ref($x). Named unary, same bound as defined: the no-paren
       argument stops at comparisons, so `!ref $a and !ref $b` is two
       calls and `ref $x ? 1 : 0` tests the result. parseExpr() here
       swallowed the `and` (Pod::Simple's `_wrap_up` then stringified
       formatting-code nodes). A bare `ref` before and/or/? is `ref $_`. */
    if (check(TK::KW_REF)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        TK rnx = cur().kind;
        if (rnx == TK::RBRACE || rnx == TK::SEMI || rnx == TK::RPAREN ||
            rnx == TK::COMMA || rnx == TK::EOF_TOK ||
            rnx == TK::KW_AND || rnx == TK::KW_OR ||
            rnx == TK::AND || rnx == TK::OR || rnx == TK::OR2 ||
             rnx == TK::AND2 || rnx == TK::DEFINED_OR ||
            rnx == TK::QUESTION) {
            auto n = std::make_unique<Node>(); n->kind = NK::RefFunc;
            n->left = makeScalar("_", line); n->line = line;
            if (hasParen) consume(TK::RPAREN, ")");
            return n;
        }
        NodePtr inner = hasParen ? parseExpr() : parseShift();
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::RefFunc;
        n->left = std::move(inner); n->line = line;
        return n;
    }

    /* defined($x)  or  defined $x  (D34: parens used to be mandatory — a
       hard parse error on one of the single most common Perl idioms,
       `if (defined $x) {...}`). Real Perl's `defined` is a "named unary
       operator": without parens it binds tighter than comparisons/equality
       but looser than shift/additive/multiplicative, so `defined $x && $y`
       must parse as `(defined $x) && $y`, not `defined($x && $y)`, and
       `defined $x + 1` must parse as `defined($x + 1)`. Calling parseShift()
       (rather than the full parseExpr()) for the no-parens case reproduces
       exactly that precedence, since parseShift already sits directly
       below parseBinding/parseCmp and directly above parseAdd/parseMul in
       this parser's own precedence chain. An explicit paren still parses
       the full expression inside, same as before — parens always override
       precedence regardless of what's outside them. */
    if (check(TK::KW_DEFINED)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        /* bare `defined` (no argument, block/closer next): real Perl's
           named-unary with implicit $_ — `grep { defined } @list` */
        TK nx = cur().kind;
        if (nx == TK::RBRACE || nx == TK::SEMI || nx == TK::RPAREN ||
            nx == TK::COMMA || nx == TK::EOF_TOK ||
            /* D299f: `defined ? a : b`, `defined && ...`, `defined or ...` */
            nx == TK::QUESTION || nx == TK::COLON || nx == TK::AND2 || nx == TK::OR2 ||
            nx == TK::KW_AND || nx == TK::KW_OR || nx == TK::KW_IF || nx == TK::KW_UNLESS) {
            if (hasParen && nx == TK::RPAREN) advance();
            auto n = std::make_unique<Node>(); n->kind = NK::DefinedFunc;
            n->left = makeScalar("_", line); n->line = line;
            return n;
        }
        /* D228: `defined &NAME` / `defined(&NAME)` checks that the sub
           exists. It must not call it — `defined &DEBUG` in a BEGIN is
           how Pod::Simple::Transcode installs a missing constant.
           `defined &NAME()` (parens on the sub) still calls. */
        if (NodePtr t = parseAmpSubTest(line, hasParen, false)) return t;
        NodePtr inner = hasParen ? parseExpr() : parseShift();
        
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::DefinedFunc;
        n->left = std::move(inner); n->line = line;
        return n;
    }

    /* exists $h{key}  or  exists $arr[N]  (with optional parens) */
    if (check(TK::KW_EXISTS)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        if (NodePtr t = parseAmpSubTest(line, hasParen, true)) return t;
        consume(TK::SCALAR, "$");
        std::string nm = cur().text; advance();
        auto n = std::make_unique<Node>(); n->kind = NK::ExistsFunc;
        n->name = nm; n->line = line;
        /* exists $ref->{key} / exists $ref->[$i] */
        if (check(TK::ARROW)) {
            auto base = makeScalar(nm, line);
            n->left = parseSubscript(std::move(base), line);
            n->sval = "expr";
            n->name = "";
            if (hasParen) consume(TK::RPAREN, ")");
            return n;
        }
        if (check(TK::LBRACKET)) {
            advance();
            n->left = parseExpr();
            consume(TK::RBRACKET, "]");
            n->sval = "array";
        } else {
            consume(TK::LBRACE, "{");
            n->left = parseHashKeySingle();
            consume(TK::RBRACE, "}");
        }
        /* exists $_[0]->{key} / $h{a}->[1]: the element is a reference, so
           this is the `$ref->...` form with that element as the base. */
        if (check(TK::ARROW)) {
            auto elem = std::make_unique<Node>();
            elem->kind = (n->sval == "array") ? NK::ArrayElem : NK::HashElem;
            elem->name = nm; elem->left = std::move(n->left); elem->line = line;
            n->left = parseSubscript(std::move(elem), line);
            n->sval = "expr";
            n->name = "";
            if (hasParen) consume(TK::RPAREN, ")");
            return n;
        }
        /* exists $h{a}{b} / $h{a}[0] — extra subscripts in args */
        while (check(TK::LBRACE) || check(TK::LBRACKET)) {
            auto sub = std::make_unique<Node>();
            sub->line = n->line;
            if (match(TK::LBRACKET)) {
                sub->sval = "array";
                sub->left = parseExpr();
                consume(TK::RBRACKET, "]");
            } else {
                advance(); /* { */
                sub->sval = "hash";
                sub->left = parseHashKeySingle();
                consume(TK::RBRACE, "}");
            }
            n->args.push_back(std::move(sub));
        }
        if (hasParen) consume(TK::RPAREN, ")");
        return n;
    }

    /* delete $h{key} / delete $arr[N] /
       delete @h{k1,k2} / delete @arr[i,j] (D81 slice forms) */
    if (check(TK::KW_DELETE)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        bool kvSlice = check(TK::HASH) && pos_ + 2 < toks_.size() &&
                       (toks_[pos_ + 2].kind == TK::LBRACE || toks_[pos_ + 2].kind == TK::LBRACKET ||
                        toks_[pos_ + 1].kind == TK::SCALAR);
        if (check(TK::ARRAY) || kvSlice) {
            /* slice-form: delete @name{...} or delete @name[...]; D299c:
               also @{EXPR}{...} / @$ref{...} (n->left is the reference)
               and the key/value slices %h{...} / %a[...] (ival 1) */
            advance();
            std::string nm;
            NodePtr refExpr;
            if (check(TK::LBRACE)) {
                advance();
                refExpr = parseExpr();
                consume(TK::RBRACE, "}");
            } else if (check(TK::SCALAR)) {
                advance();
                refExpr = makeScalar(cur().text, line);
                advance();
            } else {
                nm = cur().text; advance();
            }
            auto n = std::make_unique<Node>(); n->kind = NK::DeleteFunc;
            n->name = nm; n->line = line;
            n->left = std::move(refExpr);
            if (kvSlice) n->ival = 1;
            if (check(TK::LBRACKET)) {
                advance();
                n->sval = "array_slice";
                while (!check(TK::RBRACKET) && !check(TK::EOF_TOK)) {
                    /* D137: qw(...) index spec spreads into individual
                       string indices. */
                    if (check(TK::QWORDS)) {
                        std::istringstream ss(cur().text);
                        std::string w;
                        while (ss >> w) n->args.push_back(makeStr(w, line));
                        advance();
                    } else {
                        n->args.push_back(parseExpr());
                    }
                    if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
                }
                consume(TK::RBRACKET, "]");
            } else {
                consume(TK::LBRACE, "{");
                n->sval = "hash_slice";
                inKeyContext_ = true;
                while (!check(TK::RBRACE) && !check(TK::EOF_TOK)) {
                    /* D137: qw(...) key spec spreads into individual
                       string keys (real Perl: delete @h{qw(a b)) is
                       delete @h{('a','b'))). */
                    if (check(TK::QWORDS)) {
                        std::istringstream ss(cur().text);
                        std::string w;
                        while (ss >> w) n->args.push_back(makeStr(w, line));
                        advance();
                    } else {
                        n->args.push_back(parseExpr());
                    }
                    if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
                }
                inKeyContext_ = false;
                consume(TK::RBRACE, "}");
            }
            if (hasParen) consume(TK::RPAREN, ")");
            return n;
        }
        /* `delete *$glob->{key}` / `delete *$arr[i]` / `delete *$scalar`:
           the argument is a typeglob-deref (`*$name`), not a bare scalar.
           Real Perl removes a slot from that glob's symbol table. perlc
           models every symbol-table element delete in scalar context as
           undef (see DeleteFunc sval="glob_del"), which is exactly the
           correct result here — so parse the argument as a general
           expression and flag it as a glob-symbol delete. Found via
           /usr/bin/streamzip's IO::Compress::Base.pm close():
           `delete *$self->{FH}`. */
        if (check(TK::STAR)) {
            auto e = parseExpr();
            auto n = std::make_unique<Node>(); n->kind = NK::DeleteFunc;
            n->line = line; n->sval = "glob_del";
            n->left = std::move(e);
            if (hasParen) consume(TK::RPAREN, ")");
            return n;
        }
        /* $^X{key} / $^X[idx] — control scalar with a subscript. The lexer
           folds "$^H" into a single SCALAR token whose text is "^H", so the
           base is that token itself (there is no separate "$" here). Parse it
           as the base variable name and handle the following {key} / [idx] /
           ->{key} exactly like the plain $h{key} path below. Found via re.pm's
           `delete $^H{regcomp}` (was misparsed as a symbolic ${...} delete). */
        if (check(TK::SCALAR) && !cur().text.empty() && cur().text[0] == '^') {
            std::string nm = cur().text; advance();
            auto n = std::make_unique<Node>(); n->kind = NK::DeleteFunc;
            n->name = nm; n->line = line;
            if (check(TK::ARROW)) {
                auto base = makeScalar(nm, line);
                n->left = parseSubscript(std::move(base), line);
                n->sval = "expr"; n->name = "";
            } else if (check(TK::LBRACKET)) {
                advance();
                n->left = parseExpr();
                consume(TK::RBRACKET, "]");
                n->sval = "array";
            } else {
                consume(TK::LBRACE, "{");
                n->left = parseHashKeySingle();
                consume(TK::RBRACE, "}");
            }
            if (hasParen) consume(TK::RPAREN, ")");
            return n;
        }
        /* `delete <expr>->{key}` / `delete <expr>->[idx]` where the base is a
           general expression (a function call like `shift`/`pop`, a method
           chain, etc.), not a bare `$`/`@`/`%` variable. Real Perl deletes the
           element the subscript names on the expression's value; perlc models
           this as sval="expr" with the subscript chain (an ArrowDeref) in
           n->left — the same shape `delete $ref->{key}` produces — so codegen
           derefs the base and deletes the key. Found in Mojo::Reactor::Poll's
           `delete shift->{running}` (the `consume(SCALAR,"$")` below only
           handled `$`-rooted bases). */
        if (!check(TK::SCALAR) && !check(TK::ARRAY) && !check(TK::HASH) &&
            !check(TK::STAR)) {
            auto expr = parsePostfix();
            /* The argument must name an element (a subscript chain); a bare
               call/literal is not deletable. */
            if (!expr || expr->kind != NK::ArrowDeref)
                throw std::runtime_error(parseErrPrefix(line) +
                    "delete argument is not a HASH or ARRAY element");
            auto n = std::make_unique<Node>(); n->kind = NK::DeleteFunc;
            n->line = line; n->sval = "expr"; n->name = "";
            n->left = std::move(expr);
            if (hasParen) consume(TK::RPAREN, ")");
            return n;
        }
        consume(TK::SCALAR, "$");
        /* delete ${ EXPR } { KEY } — symbolic package-symbol-table delete.
           This is the canonical `no Module` un-import idiom
           (delete ${"$pkg\::"}{name} removes `name` from the caller's
           package glob). ${ EXPR } is a SymbolicDeref; the following
           { KEY } is the element to delete. perlc never executes a
           module's unimport (the import is reversed at parse time via
           importMap_, see parseUseNoStmt), so this only needs to *parse* —
           the delete is never in the executed path. */
        if (check(TK::LBRACE)) {
            advance(); /* { */
            auto base = std::make_unique<Node>();
            base->kind = NK::SymbolicDeref;
            base->line = line;
            base->left = parseHashKeySingle();
            if (!match(TK::RBRACE))
                throw std::runtime_error(parseErrPrefix(line) + "expected }");
            auto n = std::make_unique<Node>();
            n->kind = NK::DeleteFunc;
            n->line = line; n->sval = "glob_del";
            n->left = std::move(base);
            if (check(TK::LBRACE)) {
                advance(); /* { */
                n->right = parseHashKeySingle();
                if (!match(TK::RBRACE))
                    throw std::runtime_error(parseErrPrefix(line) + "expected }");
            } else {
                throw std::runtime_error(parseErrPrefix(line) +
                    "delete ${...} needs a subscript");
            }
            if (hasParen) consume(TK::RPAREN, ")");
            return n;
        }

        /* D232: delete $$ref{key} / delete $$ref[idx]. Real Perl treats
           the adjacent subscript as one deref of the scalar
           (`$ref->{key}`), the same shape as D63's `$$name{key}` read.
           `delete $$ref->{key}` keeps the extra scalar deref: the base
           is `$$ref`, then `->`. Pod::Text uses `delete $$self{opt_stderr}`. */
        if (check(TK::SCALAR)) {
            advance();
            const std::string &nxt = cur().text;
            bool isIdent = !nxt.empty() &&
                (std::isalpha(static_cast<unsigned char>(nxt[0])) || nxt[0] == '_');
            if (!isIdent)
                throw std::runtime_error(parseErrPrefix(line) +
                    "expected name after $$ in delete");
            std::string dnm = cur().text; advance();
            auto n = std::make_unique<Node>(); n->kind = NK::DeleteFunc;
            n->line = line; n->sval = "expr"; n->name = "";
            if (check(TK::ARROW)) {
                auto inner = std::make_unique<Node>();
                inner->kind = NK::DerefScalar;
                inner->left = makeScalar(dnm, line);
                inner->line = line;
                n->left = parseSubscript(std::move(inner), line);
            } else if (check(TK::LBRACKET) || check(TK::LBRACE)) {
                auto ad = std::make_unique<Node>();
                ad->kind = NK::ArrowDeref; ad->line = line;
                ad->left = makeScalar(dnm, line);
                if (match(TK::LBRACKET)) {
                    ad->sval = "array";
                    ad->right = parseExpr();
                    consume(TK::RBRACKET, "]");
                } else {
                    advance();
                    ad->sval = "hash";
                    ad->right = parseHashKeySingle();
                    consume(TK::RBRACE, "}");
                }
                n->left = std::move(ad);
            } else {
                throw std::runtime_error(parseErrPrefix(line) +
                    "delete argument is not a HASH or ARRAY element");
            }
            if (hasParen) consume(TK::RPAREN, ")");
            return n;
        }
        std::string nm = cur().text; advance();
        auto n = std::make_unique<Node>(); n->kind = NK::DeleteFunc;
        n->name = nm; n->line = line;
        /* delete $ref->{key} / delete $ref->[$i] */
        if (check(TK::ARROW)) {
            auto base = makeScalar(nm, line);
            n->left = parseSubscript(std::move(base), line);
            n->sval = "expr";
            n->name = "";
            if (hasParen) consume(TK::RPAREN, ")");
            return n;
        }
        if (check(TK::LBRACKET)) {
            advance();
            n->left = parseExpr();
            consume(TK::RBRACKET, "]");
            n->sval = "array";
        } else {
            consume(TK::LBRACE, "{");
            n->left = parseHashKeySingle();
            consume(TK::RBRACE, "}");
        }
        /* D267: `delete $_[0]{htext}` / `delete $a[i]{k}` / `delete $h{k}[i]`.
           The first subscript names the container element (a ref). A
           following `[` / `{` / `->` is another subscript of that
           element, and delete removes the last one. Without this, the
           `{key}` was left for the next statement — a bare block after
           `my $h = delete $_[0]`, or `expected ) but got '{'` inside
           `$_[0]->idify(delete $_[0]{htext})` (Pod::Simple::XHTML). */
        if (check(TK::LBRACKET) || check(TK::LBRACE) || check(TK::ARROW)) {
            auto elem = std::make_unique<Node>();
            elem->kind = (n->sval == "array") ? NK::ArrayElem : NK::HashElem;
            elem->name = nm;
            elem->left = std::move(n->left);
            elem->line = line;
            NodePtr full = parseSubscript(std::move(elem), line);
            if (!full || full->kind != NK::ArrowDeref)
                throw std::runtime_error(parseErrPrefix(line) +
                    "delete argument is not a HASH or ARRAY element");
            n->left = std::move(full);
            n->sval = "expr";
            n->name = "";
        }
        if (hasParen) consume(TK::RPAREN, ")");
        return n;
    }

    /* keys %h / keys %{$ref} / keys %$ref  (and values) */
    if (check(TK::KW_KEYS) || check(TK::KW_VALUES)) {
        bool isKeys = check(TK::KW_KEYS); advance();
        bool hasParen = match(TK::LPAREN);
        consume(TK::HASH, "%");
        auto n = std::make_unique<Node>();
        n->kind = isKeys ? NK::KeysFunc : NK::ValuesFunc;
        n->line = line;
        if (check(TK::LBRACE)) {           /* %{expr} */
            advance();
            n->left = parseExpr();
            consume(TK::RBRACE, "}");
        } else if (check(TK::SCALAR)) {    /* %$ref */
            advance();
            std::string nm = cur().text; advance();
            n->left = makeScalar(nm, line);
        } else {                           /* %name */
            n->name = cur().text; advance();
        }
        if (hasParen) consume(TK::RPAREN, ")");
        return n;
    }

    /* sort LIST  or  sort { CMP } LIST  or  sort keys %h  or  sort @arr */
    if (check(TK::KW_SORT)) {
        advance();
        /* sort({ BLOCK } LIST) — the whole call, block included, wrapped in
           one set of parens (real Perl allows this; found via a real
           /usr/bin/podebconf-report-po-like script using
           `sort({ $a->[0] <=> $b->[0] } @list)`). Detected by peeking past
           a leading LPAREN for an immediately-following LBRACE; otherwise
           the LPAREN is left alone for the ordinary `sort(LIST)` path
           below. */
        bool sortWrapParen = false;
        if (check(TK::LPAREN)) {
            size_t save = pos_;
            advance();
            if (check(TK::LBRACE)) {
                sortWrapParen = true;
            } else {
                pos_ = save;
            }
        }
        auto finishSort = [&](NodePtr n) -> NodePtr {
            if (sortWrapParen) consume(TK::RPAREN, ")");
            return n;
        };
        /* detect sort { $a <=> $b } or { $b <=> $a } or sort { BLOCK } */
        std::string sortMode;
        NodePtr sortBlock;
        if (check(TK::LBRACE)) {
            size_t save = pos_;
            advance(); // {
            std::string first, op, second;
            if (check(TK::SCALAR)) { advance(); first = cur().text; advance(); }
            if (check(TK::SPACESHIP))                { op = "num"; advance(); }
            else if (check(TK::IDENT) && cur().text == "cmp") { op = "str"; advance(); }
            if (check(TK::SCALAR)) { advance(); second = cur().text; advance(); }
            if (!op.empty() && check(TK::RBRACE) && !first.empty() && !second.empty()) {
                advance(); // }
                if      (first == "a" && second == "b") sortMode = op + "_asc";
                else if (first == "b" && second == "a") sortMode = op + "_desc";
            }
            if (sortMode.empty()) {
                pos_ = save; /* restore — parse as arbitrary block */
                sortBlock = parseBlock();
                sortMode = "custom";
            }
        }
        /* sort SUBNAME LIST — named comparator sub, no braces. Disambiguate
           from "sort LIST-EXPR" (where the list happens to start with a
           bareword, e.g. a constant) using the same rule real Perl uses:
           ANY bareword immediately after `sort` (not a comma/fat-arrow/
           semicolon/EOF right after it) is SUBNAME, and everything
           following — including `(...)` — is parsed as the LIST via the
           normal dispatch below. This is NOT "call the bareword as a
           function": `sort get_nums()` sorts an EMPTY list (SUBNAME +
           empty parenthesized list) in real Perl, not the result of
           calling get_nums() — confirmed directly against real Perl
           (`sort get_nums()` → (), `sort get_nums(9,9)` → sorts (9,9)
           using get_nums as the comparator). A bareword followed by
           `,`/`=>`/`;`/EOF is just a plain list element/string instead. */
        std::string sortSubName;
        if (sortMode.empty() && check(TK::IDENT)) {
            TK nextTk = pos_ + 1 < (int)toks_.size() ? toks_[pos_ + 1].kind : TK::EOF_TOK;
            if (nextTk != TK::COMMA && nextTk != TK::FATARROW &&
                nextTk != TK::SEMI && nextTk != TK::EOF_TOK) {
                sortSubName = cur().text;
                advance();
                sortMode = "subname";
            }
        }
        NodeList elems;
        /* sort (list) or sort list-expr */
        if (check(TK::KW_KEYS) || check(TK::KW_VALUES)) {
            /* the SortFunc sorts a copy; the keys/values list needs no
               pre-sort of its own (it used to be sorted twice) */
            auto inner = parsePrimary();
            auto n = std::make_unique<Node>(); n->kind = NK::SortFunc;
            n->left = std::move(inner); n->sval = sortMode; n->line = line;
            n->body = std::move(sortBlock); n->name = sortSubName;
            return finishSort(std::move(n));
        }
        if (check(TK::ARRAY)) {
            auto inner = parsePrimary();
            auto n = std::make_unique<Node>(); n->kind = NK::SortFunc;
            n->left = std::move(inner); n->sval = sortMode; n->line = line;
            n->body = std::move(sortBlock); n->name = sortSubName;
            return finishSort(std::move(n));
        }
        if (check(TK::LPAREN) || check(TK::QWORDS)) {
            if (check(TK::QWORDS)) {
                /* sort { } qw(a b c) — expand inline */
                std::string text = cur().text; advance();
                std::istringstream iss(text); std::string w;
                while (iss >> w) elems.push_back(makeStr(w, line));
            } else {
                advance();
                while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
                    elems.push_back(parseExpr());
                    if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
                }
                consume(TK::RPAREN, ")");
            }
        } else if (!check(TK::SEMI) && !check(TK::RBRACE) && !check(TK::RPAREN) &&
                   !check(TK::EOF_TOK) && !isModifier()) {
            /* sort LIST-EXPR — any other list-producing expression not
               special-cased above: sort grep{...}@arr, sort map{...}@arr,
               sort some_func(), sort reverse @arr, etc. Previously fell
               through with `elems` never populated, silently becoming
               sort() (an empty list, no error). Parse it as a single
               expression and let it flow through n->left the same way
               `sort keys %h` / `sort @arr` already do — emitArrayPtr's
               existing GrepFunc/MapFunc/Call/etc. cases pick it up from
               there with no codegen changes needed. */
            auto inner = parseLowNot();
            if (check(TK::COMMA) || check(TK::FATARROW)) {
                /* D150: `sort { ... } 1, 3, 2` — an unparenthesized
                   comma list; collect it like the (LIST) form below. */
                elems.push_back(std::move(inner));
                while (match(TK::COMMA) || match(TK::FATARROW)) {
                    if (check(TK::SEMI) || check(TK::RBRACE) || check(TK::RPAREN) ||
                        check(TK::EOF_TOK) || isModifier())
                        break;
                    elems.push_back(parseLowNot());
                }
            } else {
                auto n = std::make_unique<Node>(); n->kind = NK::SortFunc;
                n->left = std::move(inner); n->sval = sortMode; n->line = line;
                n->body = std::move(sortBlock); n->name = sortSubName;
                return finishSort(std::move(n));
            }
        }
        auto n = std::make_unique<Node>(); n->kind = NK::SortFunc;
        n->args = std::move(elems); n->sval = sortMode; n->line = line;
        n->body = std::move(sortBlock); n->name = sortSubName;
        return finishSort(std::move(n));
    }

    /* pop / shift */
    if (check(TK::KW_POP) || check(TK::KW_SHIFT)) {
        bool isPop = check(TK::KW_POP); advance();
        bool hasParen = match(TK::LPAREN);
        std::string nm = subDepth_ > 0 ? "_" : "ARGV"; /* default: @_ in sub, @ARGV at top level */
        NodePtr refExpr;
        if (check(TK::ARRAY)) {
            advance();
            if (check(TK::LBRACE)) {
                advance();
                refExpr = parseExpr();
                consume(TK::RBRACE, "}");
                nm.clear();
            } else if (check(TK::SCALAR)) {
                advance();
                std::string rnm = cur().text; advance();
                refExpr = makeScalar(rnm, line);
                nm.clear();
            } else {
                nm = cur().text; advance();
            }
        }
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>();
        n->kind = isPop ? NK::PopExpr : NK::ShiftExpr;
        n->name = nm; n->line = line;
        if (refExpr) n->left = std::move(refExpr);
        return n;
    }

    /* chomp / chop */
    if (check(TK::KW_CHOMP) || check(TK::KW_CHOP)) {
        bool isChomp = check(TK::KW_CHOMP); advance();
        bool hasParen = match(TK::LPAREN);
        NodePtr inner;
        if (hasParen) {
            inner = parseExpr();
            consume(TK::RPAREN, ")");
        } else if (check(TK::SEMI) || check(TK::RBRACE) || check(TK::EOF_TOK) || isModifier()) {
            inner = makeScalar("_", line); /* default to $_ */
        } else {
            inner = parseExpr();
        }
        auto n = std::make_unique<Node>(); n->kind = NK::ChompFunc;
        n->left = std::move(inner); n->sval = isChomp ? "chomp" : "chop";
        n->line = line; return n;
    }

    /* length */
    if (check(TK::KW_LENGTH)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        auto inner = parseNamedUnaryArg(hasParen, line);
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::LengthFunc;
        n->left = std::move(inner); n->line = line; return n;
    }

    /* substr($str, $off [, $len]) */
    if (check(TK::KW_SUBSTR)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        NodeList args;
        while (args.size() < 4 && !check(TK::RPAREN) && !check(TK::EOF_TOK)) {
            if (!hasParen && (check(TK::RBRACE) || check(TK::SEMI))) break; /* D190 */
            args.push_back(parseExpr());
            if (!match(TK::COMMA)) break;
        }
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::SubstrFunc;
        n->args = std::move(args); n->line = line; return n;
    }

    /* join($sep, @arr / list) */
    if (check(TK::KW_JOIN)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        NodePtr sep = parseListOpArg(hasParen);
        /* `join '' => "a", "b"` — fatarrow is a comma (Pod::Simple::BlackBox). */
        if (!(match(TK::COMMA) || match(TK::FATARROW))) {
            /* join with only a separator is legal and yields the empty string */
        }
        NodeList rest;
        while (!check(TK::RPAREN) && !check(TK::SEMI) && !check(TK::EOF_TOK)) {
            if (!hasParen && check(TK::RBRACE)) break; /* D190 */
            if (check(TK::FATARROW)) break;
            rest.push_back(parseListOpArg(hasParen));
            if (!(match(TK::COMMA) || match(TK::FATARROW))) break;
        }
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::JoinFunc;
        n->left = std::move(sep); n->args = std::move(rest); n->line = line;
        return n;
    }

    /* readline: <$fh>, <STDIN>, <> */
    if (check(TK::READLINE)) {
        std::string fhname = cur().text; advance();
        auto n = std::make_unique<Node>(); n->kind = NK::Readline; n->sval = fhname; n->line = line;
        return n;
    }

    /* open([my] $fh, mode, filename) or open(FH, ...) bare typeglob */
    if (check(TK::KW_OPEN) || (check(TK::IDENT) && cur().text == "CORE::open")) {
        advance();
        bool hasParen = match(TK::LPAREN);
        bool isMy = match(TK::KW_MY);
        std::string fhname;
        std::string tag;
        NodePtr fhExpr;
        if (!isMy && check(TK::SCALAR) && peek(1).kind == TK::IDENT &&
            (peek(2).kind == TK::ARROW || peek(2).kind == TK::LBRACE ||
             peek(2).kind == TK::LBRACKET)) {
            /* #11: open($self->{out}, ...), open($h{fh}, ...) — an element */
            fhExpr = parseListOpArg(hasParen);
            tag = "expr";
        } else if (check(TK::SCALAR)) {
            advance();
            fhname = consume(TK::IDENT, "filehandle name").text;
            tag = isMy ? "my" : "";
        } else if (check(TK::IDENT)) {
            fhname = cur().text; advance();
            tag = "bare";
            knownBareFH_.insert(fhname);
        } else {
            consume(TK::SCALAR, "$");
        }
        match(TK::COMMA);
        NodeList args;
        while (true) {
            if (hasParen && check(TK::RPAREN)) break;
            if (check(TK::SEMI) || check(TK::EOF_TOK)) break;
            if (!hasParen && check(TK::RBRACE)) break; /* D190 */
            args.push_back(parseListOpArg(hasParen));
            if (!match(TK::COMMA)) break;
        }
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::OpenFunc; n->line = line;
        n->name = fhname; n->sval = tag; n->args = std::move(args);
        n->left = std::move(fhExpr);
        return n;
    }

    /* close($fh) */
    if (check(TK::KW_CLOSE)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        auto fh = parseFhArg(hasParen);
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::CloseFunc; n->line = line;
        n->left = std::move(fh);
        return n;
    }

    /* eof($fh) */
    if (check(TK::KW_EOF)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        NodePtr fh;
        if (!check(TK::RPAREN) && !check(TK::SEMI) && !check(TK::EOF_TOK))
            fh = parseFhArg(hasParen);
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::EofFunc; n->line = line;
        n->left = std::move(fh);
        return n;
    }

    /* unlink LIST */
    if (check(TK::KW_UNLINK)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        auto n = std::make_unique<Node>(); n->kind = NK::UnlinkFunc; n->line = line;
        while (!check(TK::SEMI) && !check(TK::EOF_TOK) &&
               !(hasParen && check(TK::RPAREN))) {
            if (!hasParen && check(TK::RBRACE)) break; /* D190 */
            n->args.push_back(parseListOpArg(hasParen));
            if (!match(TK::COMMA)) break;
        }
        if (hasParen) consume(TK::RPAREN, ")");
        return n;
    }

    /* die [EXPR] — also usable in expression context, e.g. open(...) or die "..." */
    if (check(TK::KW_DIE)) {
        advance();
        NodePtr msg;
        /* D155: bare `die` before `}` (`open(...) or die }`) */
        if (!check(TK::SEMI) && !isModifier() && !check(TK::EOF_TOK) && !check(TK::RPAREN) &&
            !check(TK::RBRACE) && !check(TK::RBRACKET) && !check(TK::COLON))
            msg = parseLowNot();
        auto n = std::make_unique<Node>(); n->kind = NK::DieStmt; n->line = line;
        n->left = std::move(msg);
        return n;
    }

    /* D172: last/next/redo [LABEL] — also usable in expression
       context, most commonly as the trailing operand of a comma
       expression immediately followed by an `if`/`unless` modifier:
       `$x = $_, last if COND;` (found verbatim in real
       /usr/bin/perlbug and /usr/bin/perlthanks:
       `$sendmail = $_, last if -e $_;`). Previously these three were
       only ever recognized at full-statement dispatch (parseStmt),
       so a bare `last`/`next`/`redo` appearing as a comma-expression
       operand — a position parsePrimary must also handle — was an
       "unexpected token" parse error. Reuses the same
       parseLastNextRedoBody() the statement-level dispatch already
       calls (optional LABEL, no leading keyword/trailing `;` of its
       own) — the AST node it returns is identical either way. */
    if (check(TK::KW_LAST))  { advance(); return parseLastNextRedoBody(NK::Last, line); }
    if (check(TK::KW_NEXT))  { advance(); return parseLastNextRedoBody(NK::Next, line); }
    /* D370: `goto &$import` as a comma-expression operand (Module/Load.pm's
       load(), reached via /usr/bin/cpan) — a position parsePrimary must also
       handle, mirroring last/next above. Reuses parseGotoBody (the
       statement-level dispatch calls the same helper). */
    if (check(TK::KW_GOTO))  { advance(); return parseGotoBody(line); }
    if (check(TK::KW_RETURN) && !inKeyContext_) return parseReturn();   /* #11: `X or f(), return` */
    /* #11: `readline FH` — a bareword handle operand */
    if (!inKeyContext_ && check(TK::IDENT) && cur().text == "readline" &&
        peek(1).kind == TK::IDENT && peek(2).kind != TK::FATARROW &&
        peek(2).kind != TK::LPAREN && peek(2).kind != TK::ARROW && !resolveImport("readline")) {
        advance();
        auto fh = makeStr(cur().text, line); fh->name = "bareword"; advance();
        auto n = std::make_unique<Node>(); n->kind = NK::Call;
        n->name = "readline"; n->line = line;
        n->args.push_back(std::move(fh));
        return n;
    }
    /* #11: `times` takes no operand: always the builtin call (unless a
       hash key / fat-comma name) — `(mytime, times, ...)` in Benchmark */
    if (!inKeyContext_ && check(TK::IDENT) && cur().text == "times" &&
        peek(1).kind != TK::FATARROW && peek(1).kind != TK::ARROW && !resolveImport("times")) {
        advance();
        if (check(TK::LPAREN) && peek(1).kind == TK::RPAREN) { advance(); advance(); }
        auto n = std::make_unique<Node>(); n->kind = NK::Call;
        n->name = "times"; n->args = NodeList{}; n->line = line;
        return n;
    }
    /* #11: push / unshift as a value: `-f && /re/ && push @tests => $n` */
    if (!inKeyContext_ && check(TK::KW_PUSH) && peek(1).kind != TK::FATARROW) return parsePush();
    if (!inKeyContext_ && check(TK::KW_UNSHIFT) && peek(1).kind != TK::FATARROW) return parseUnshift();
    /* #11: print / say / printf as a value: `unless (print $fh $data)` */
    if (!inKeyContext_ && (check(TK::KW_PRINT) || check(TK::KW_SAY)) && peek(1).kind != TK::FATARROW)
        return parsePrint(check(TK::KW_SAY));
    if (!inKeyContext_ && check(TK::KW_PRINTF) && peek(1).kind != TK::FATARROW) {
        advance();
        return parsePrintfBody(line);
    }
    if (check(TK::KW_REDO))  { advance(); return parseLastNextRedoBody(NK::Redo, line); }

    /* 'my $var [= expr]' / 'our $var [= expr]' in expression context (e.g.
       while (my $line = <$fh>). The `our` form was a hard parse error
       ("unexpected token 'our'") before — real Perl treats both as chainable
       assignment expressions, so `our $a = our $b = 5;` must parse. */
    if ((check(TK::KW_MY) || check(TK::KW_OUR)) && peek(1).kind == TK::SCALAR) {
        bool isOur = check(TK::KW_OUR);
        advance();  /* my/our */
        pos_++;     /* $ */
        std::string vname = advance().text;
        auto n = std::make_unique<Node>(); n->kind = NK::My; n->line = line;
        n->name = "$" + vname;
        if (isOur) n->ival |= 2; /* package global even in expression context */
        if (check(TK::ASSIGN)) { advance(); n->right = parseAssign(); }
        return n;
    }
    /* D130: 'my @arr [= expr]' / 'my %hash [= expr]' in expression
       context (e.g. if (my @rows = fetch())) — a single array/hash
       variable declared inline as a condition, no parens around the
       declaration. The parenthesized multi-variable list form
       (`my ($a,$b) = ...`) was already handled below; this is the
       single-array/hash-sigil form that fell through entirely before,
       hitting the generic bareword-call parser and failing on `my`. */
    if (check(TK::KW_MY) && (peek(1).kind == TK::ARRAY || peek(1).kind == TK::HASH)) {
        advance();  /* my */
        bool isArr = check(TK::ARRAY);
        char sigil = isArr ? '@' : '%';
        advance();  /* sigil */
        std::string vname = advance().text;
        auto n = std::make_unique<Node>(); n->kind = NK::My; n->line = line;
        n->name = std::string(1, sigil) + vname;
        if (check(TK::ASSIGN)) { advance(); n->right = parseAssign(); }
        return n;
    }
    /* 'my ($a, $b, ...) = expr' in expression context (e.g. while (my ($k,$v) = each %h)) */
    if (check(TK::KW_MY) && peek(1).kind == TK::LPAREN) {
        advance();  /* my */
        advance();  /* ( */
        NodeList vars;
        while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
            if (check(TK::SCALAR)) {
                advance(); /* $ */
                std::string vn = cur().text; advance();
                auto vnode = std::make_unique<Node>(); vnode->kind = NK::My;
                vnode->name = "$" + vn; vnode->line = line;
                vars.push_back(std::move(vnode));
            } else if (check(TK::KW_UNDEF)) {   /* undef keeps its position */
                advance();
                auto u = std::make_unique<Node>(); u->kind = NK::UndefLit; u->line = line;
                vars.push_back(std::move(u));
            }
            if (!match(TK::COMMA)) break;
        }
        consume(TK::RPAREN, ")");
        /* #11: no `=` — the declaration itself (`read $fh, my ($buf), N`):
           the variable, or the list of them */
        if (!check(TK::ASSIGN)) {
            if (vars.size() == 1 && vars[0]->kind == NK::My) return std::move(vars[0]);
            auto l = std::make_unique<Node>(); l->kind = NK::ArrayLit; l->args = std::move(vars); l->line = line;
            return l;
        }
        /* build a list assignment node */
        auto lhs = std::make_unique<Node>(); lhs->kind = NK::ArrayLit; lhs->args = std::move(vars); lhs->line = line;
        auto asgn = std::make_unique<Node>(); asgn->kind = NK::Assign; asgn->line = line;
        asgn->left = std::move(lhs);
        if (check(TK::ASSIGN)) { advance(); asgn->right = parseAssign(); }
        return asgn;
    }

    /* sprintf($fmt, args...) */
    if (check(TK::KW_SPRINTF)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        NodePtr fmt = parseListOpArg(hasParen);
        NodeList args;
        /* A trailing comma before `)` ends the list. Without parens the
           `)` belongs to an enclosing call (`$o->whine(sprintf "...",
           $x,)` in Pod::Simple::BlackBox). */
        while (match(TK::COMMA) || match(TK::FATARROW)) {
            if (check(TK::RPAREN)) break;
            if (!hasParen && isModifier()) break;
            if (check(TK::SEMI) || check(TK::EOF_TOK)) break;
            if (!hasParen && check(TK::RBRACE)) break; /* D190 */
            args.push_back(parseListOpArg(hasParen));
        }
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::SprintfFunc; n->line = line;
        n->left = std::move(fmt); n->args = std::move(args);
        return n;
    }

    /* pack(FORMAT, args...) */
    if (check(TK::KW_PACK)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        NodePtr fmt = parseListOpArg(hasParen);
        NodeList args;
        while (match(TK::COMMA) || match(TK::FATARROW)) {
            if (check(TK::RPAREN)) break;
            if (!hasParen && isModifier()) break;
            if (check(TK::SEMI) || check(TK::EOF_TOK)) break;
            if (!hasParen && check(TK::RBRACE)) break; /* D190 */
            args.push_back(parseListOpArg(hasParen));
        }
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::PackFunc; n->line = line;
        n->left = std::move(fmt); n->args = std::move(args);
        return n;
    }

    /* unpack(FORMAT, string) */
    if (check(TK::KW_UNPACK)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        NodePtr fmt = parseExpr();
        match(TK::COMMA);
        NodePtr str = parseExpr();
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::UnpackFunc; n->line = line;
        n->left = std::move(str); n->args.push_back(std::move(fmt));
        return n;
    }

    /* split(/pat/, $str) or split($sep, $str) */
    if (check(TK::KW_SPLIT)) {
        advance();
        bool hasParen = match(TK::LPAREN);
        NodePtr sep;
        /* first arg: regex literal or string */
        bool regexSplit = false;
        std::string splitPat, splitFlags;
        if (check(TK::REGEX)) {
            std::string txt = cur().text; advance();
            size_t sp = txt.find('\x01');
            splitPat   = txt.substr(0, sp);
            splitFlags = (sp != std::string::npos) ? txt.substr(sp + 1) : "";
            regexSplit = true;
            sep = makeStr(splitPat, line); /* placeholder, not used for regex split */
        } else if (check(TK::RPAREN) || check(TK::SEMI) || check(TK::EOF_TOK) ||
                   check(TK::RBRACE) || check(TK::RBRACKET) || isModifier()) {
            sep = makeStr(" ", line);   /* D299f: bare `split` is split ' ', $_ */
        } else {
            sep = parseExpr();
        }
        match(TK::COMMA) || match(TK::FATARROW);
        /* D248: map { split /pat/ } LIST (Pod::Man outindex). The
           pattern is the whole call. A block-ending brace is not the
           string being split. A closing bracket is not either. */
        auto splitArgEnd = [&]() {
            return check(TK::RPAREN) || check(TK::SEMI) || check(TK::EOF_TOK)
                || check(TK::RBRACE) || check(TK::RBRACKET) || isModifier();
        };
        NodePtr str;
        if (!splitArgEnd())
            str = parseExpr();
        /* D118: optional 3rd LIMIT argument — split(/:/, $line, 2) — was a
           hard parse error before (only 2 args were ever consumed). Stored
           in n->args[0] when present; absent means "no limit" (real Perl:
           omitted/zero limit strips trailing empty fields; codegen passes
           0 as the limit sentinel for that case, matching real Perl's
           "omitted or zero" equivalence). */
        NodePtr limitExpr;
        if ((match(TK::COMMA) || match(TK::FATARROW)) && !splitArgEnd()) {
            limitExpr = parseExpr();
        }
        if (hasParen) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::SplitFunc;
        n->left = std::move(sep); n->right = std::move(str); n->line = line;
        if (regexSplit) {
            n->ival = 1; n->sval = splitPat; n->name = splitFlags;
            /* `split /$pat/` interpolates like `=~ /$pat/`: n->left is
               the pattern built at runtime, ival 2 */
            if (NodePtr interp = interpRegexPattern(splitPat, line, splitFlags)) {
                n->left = std::move(interp);
                n->ival = 2;
            }
        }
        if (limitExpr) n->args.push_back(std::move(limitExpr));
        return n;
    }

    /* `tied VARIABLE` is a named unary: `tied $s ? 1 : 0` is
       `(tied $s) ? 1 : 0`. Codegen routes Call "tied" to perl_tied. */
    if (check(TK::IDENT) && cur().text == "tied" &&
        peek(1).kind != TK::FATARROW && peek(1).kind != TK::ARROW) {
        advance();
        bool hp = match(TK::LPAREN);
        auto inner = parseNamedUnaryArg(hp, line);
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::Call; n->name = "tied";
        n->line = line;
        n->args.push_back(std::move(inner));
        return n;
    }

    /* ── math builtins: abs, int, sqrt ─────────────────────────────────────── */
    {
        NK kind = NK::IntLit; /* placeholder */
        if      (check(TK::KW_ABS))  { kind = NK::AbsFunc;  }
        else if (check(TK::KW_INT))  { kind = NK::IntFunc;   }
        else if (check(TK::KW_SQRT)) { kind = NK::SqrtFunc;  }
        if (kind != NK::IntLit) {
            advance();
            bool hp = match(TK::LPAREN);
            auto inner = parseNamedUnaryArg(hp, line);
            if (hp) consume(TK::RPAREN, ")");
            auto n = std::make_unique<Node>(); n->kind = kind; n->line = line;
            n->left = std::move(inner); return n;
        }
    }

    /* ── string case: uc, lc, ucfirst, lcfirst ──────────────────────────── */
    {
        NK kind = NK::IntLit;
        if      (check(TK::KW_UC))      { kind = NK::UcFunc;      }
        else if (check(TK::KW_LC))      { kind = NK::LcFunc;      }
        else if (check(TK::KW_UCFIRST)) { kind = NK::UcfirstFunc; }
        else if (check(TK::KW_LCFIRST)) { kind = NK::LcfirstFunc; }
        if (kind != NK::IntLit) {
            advance();
            bool hp = match(TK::LPAREN);
            auto inner = parseNamedUnaryArg(hp, line);
            if (hp) consume(TK::RPAREN, ")");
            auto n = std::make_unique<Node>(); n->kind = kind; n->line = line;
            n->left = std::move(inner); return n;
        }
    }

    /* ── chr, ord, hex, oct ──────────────────────────────────────────────── */
    {
        NK kind = NK::IntLit;
        if      (check(TK::KW_CHR)) { kind = NK::ChrFunc; }
        else if (check(TK::KW_ORD)) { kind = NK::OrdFunc; }
        else if (check(TK::KW_HEX)) { kind = NK::HexFunc; }
        else if (check(TK::KW_OCT)) { kind = NK::OctFunc; }
        if (kind != NK::IntLit) {
            advance();
            bool hp = match(TK::LPAREN);
            auto inner = parseNamedUnaryArg(hp, line);
            if (hp) consume(TK::RPAREN, ")");
            auto n = std::make_unique<Node>(); n->kind = kind; n->line = line;
            n->left = std::move(inner); return n;
        }
    }

    /* ── rand, srand ─────────────────────────────────────────────────────── */
    if (check(TK::KW_RAND) || check(TK::KW_SRAND)) {
        bool isRand = check(TK::KW_RAND); advance();
        auto n = std::make_unique<Node>();
        n->kind = isRand ? NK::RandFunc : NK::SrandFunc; n->line = line;
        bool hp = match(TK::LPAREN);
        /* D299h: bare `rand` / `srand` before a list separator or closer */
        if (!check(TK::RPAREN) && !check(TK::SEMI) && !check(TK::EOF_TOK) && !isModifier() &&
            !check(TK::COMMA) && !check(TK::RBRACE) && !check(TK::RBRACKET) &&
            !check(TK::COLON) && !check(TK::QUESTION) && !check(TK::FATARROW) &&
            !check(TK::KW_AND) && !check(TK::KW_OR) && !check(TK::AND2) && !check(TK::OR2))
            n->left = hp ? parseExpr() : parseShift();
        if (hp) consume(TK::RPAREN, ")");
        return n;
    }

    /* ── time, localtime, gmtime ─────────────────────────────────────────── */
    if (check(TK::KW_TIME)) {
        advance();
        /* optional empty parens */
        if (match(TK::LPAREN)) consume(TK::RPAREN, ")");
        /* `time` is a lexer keyword with pre-existing (integer-only)
           builtin behavior, unlike POSIX::floor etc. (plain bareword
           calls with no keyword of their own) — so Time::HiRes's
           higher-precision override must be opt-in, only when
           `use Time::HiRes qw(time)` explicitly imported it (checked via
           importMap_, populated in main.cpp's inlineModules()). A bare
           `use Time::HiRes;` with no import list must NOT change time()'s
           behavior — confirmed against real Perl. */
        const std::string *it = resolveImport("time");
        if (it && *it == "Time::HiRes::time") {
            auto n = std::make_unique<Node>(); n->kind = NK::Call;
            n->name = *it; n->line = line;
            return n;
        }
        auto n = std::make_unique<Node>(); n->kind = NK::TimeFunc; n->line = line;
        return n;
    }
    if (check(TK::KW_LOCALTIME) || check(TK::KW_GMTIME)) {
        bool isGm = check(TK::KW_GMTIME); advance();
        auto n = std::make_unique<Node>();
        n->kind = isGm ? NK::GmtimeFunc : NK::LocaltimeFunc; n->line = line;
        bool hp = match(TK::LPAREN);
        /* #11: a named unary — `strftime "%H", localtime }` (no operand
           before `}`), `localtime $t == ...` */
        if (hp) { if (!check(TK::RPAREN)) n->left = parseExpr(); }
        else {
            TK k = cur().kind;
            bool none = k == TK::RPAREN || k == TK::RBRACE || k == TK::RBRACKET ||
                        k == TK::SEMI || k == TK::COMMA || k == TK::FATARROW ||
                        k == TK::EOF_TOK || k == TK::QUESTION || k == TK::COLON ||
                        k == TK::KW_OR || k == TK::KW_AND || k == TK::AND2 || k == TK::OR2 ||
                        k == TK::DEFINED_OR || (k == TK::IDENT && isCmpOpWord(cur().text)) ||
                        isModifier();
            if (!none) n->left = parseShift();
        }
        if (hp) consume(TK::RPAREN, ")");
        /* Time::Piece: unlike Time::HiRes's time()/sleep() override
           (opt-in per explicit import), real Time::Piece's @EXPORT
           unconditionally overrides localtime/gmtime in SCALAR context
           the moment `use Time::Piece;` appears, with no import list
           needed (confirmed against real Perl) — list context is
           untouched either way (emitArrayPtr's LocaltimeFunc/GmtimeFunc
           case doesn't consult n->name). main.cpp's inlineModules()
           populates importMap_["localtime"/"gmtime"] unconditionally for
           any `use Time::Piece;`, so this checks the map the same way
           Time::HiRes does but doesn't require it to come from an
           explicit qw(...) list. */
        const std::string *itLt = resolveImport(isGm ? "gmtime" : "localtime");
        if (itLt && *itLt == (isGm ? "Time::Piece::gmtime" : "Time::Piece::localtime"))
            n->name = "Time::Piece";
        return n;
    }

    /* ── sleep, alarm ────────────────────────────────────────────────────── */
    if (check(TK::KW_SLEEP) || check(TK::KW_ALARM)) {
        bool isSleep = check(TK::KW_SLEEP); advance();
        bool hp = match(TK::LPAREN);
        NodePtr arg;
        if (!check(TK::RPAREN) && !check(TK::SEMI) && !check(TK::EOF_TOK) && !isModifier())
            arg = parseExpr();
        if (hp) consume(TK::RPAREN, ")");
        /* `sleep` is a lexer keyword with pre-existing (integer-only)
           builtin behavior — see the `time` case above for why the
           Time::HiRes override must be opt-in via importMap_. */
        if (isSleep) {
            const std::string *it = resolveImport("sleep");
            if (it && *it == "Time::HiRes::sleep") {
                auto n = std::make_unique<Node>(); n->kind = NK::Call;
                n->name = *it; n->line = line;
                if (arg) n->args.push_back(std::move(arg));
                return n;
            }
        }
        auto n = std::make_unique<Node>();
        n->kind = isSleep ? NK::SleepFunc : NK::AlarmFunc; n->line = line;
        n->left = std::move(arg);
        return n;
    }

    /* ── List::Util: sum, min, max, uniq ────────────────────────────────── */
    if (check(TK::KW_SUM) || check(TK::KW_MIN) || check(TK::KW_MAX) || check(TK::KW_UNIQ)) {
        NK kind = check(TK::KW_SUM) ? NK::SumFunc
                : check(TK::KW_MIN) ? NK::MinFunc
                : check(TK::KW_UNIQ)? NK::UniqFunc : NK::MaxFunc;
        advance();
        auto n = std::make_unique<Node>(); n->kind = kind; n->line = line;
        bool hp = match(TK::LPAREN);
        while (!check(TK::SEMI) && !check(TK::EOF_TOK) && !isModifier()) {
            if (hp && check(TK::RPAREN)) break;
            if (!hp && check(TK::RBRACE)) break; /* D190 */
            n->args.push_back(parseListOpArg(hp));
            if (!match(TK::COMMA)) break;
        }
        if (hp) consume(TK::RPAREN, ")");
        return n;
    }

    /* ── List::Util: first, any, all, none — block form ─────────────────── */
    if (check(TK::KW_FIRST) || check(TK::KW_ANY) || check(TK::KW_ALL) || check(TK::KW_NONE)) {
        NK kind = check(TK::KW_FIRST) ? NK::FirstFunc
                : check(TK::KW_ANY)   ? NK::AnyFunc
                : check(TK::KW_NONE)  ? NK::NoneFunc : NK::AllFunc;
        advance();
        auto n = std::make_unique<Node>(); n->kind = kind; n->line = line;
        bool hp = match(TK::LPAREN);
        if (check(TK::LBRACE)) n->body = parseBlock();
        match(TK::COMMA);
        while (!check(TK::SEMI) && !check(TK::EOF_TOK) && !isModifier()) {
            if (hp && check(TK::RPAREN)) break;
            if (!hp && check(TK::RBRACE)) break; /* D190 */
            n->args.push_back(parseListOpArg(hp));
            if (!match(TK::COMMA)) break;
        }
        if (hp) consume(TK::RPAREN, ")");
        return n;
    }

    /* ── List::Util: reduce ──────────────────────────────────────────────── */
    if (check(TK::KW_REDUCE)) {
        advance();
        auto n = std::make_unique<Node>(); n->kind = NK::ReduceFunc; n->line = line;
        bool hp = match(TK::LPAREN);
        if (check(TK::LBRACE)) n->body = parseBlock();
        match(TK::COMMA);
        while (!check(TK::SEMI) && !check(TK::EOF_TOK) && !isModifier()) {
            if (hp && check(TK::RPAREN)) break;
            if (!hp && check(TK::RBRACE)) break; /* D190 */
            n->args.push_back(parseListOpArg(hp));
            if (!match(TK::COMMA)) break;
        }
        if (hp) consume(TK::RPAREN, ")");
        return n;
    }

    /* ── index, rindex ───────────────────────────────────────────────────── */
    if (check(TK::KW_INDEX) || check(TK::KW_RINDEX)) {
        bool isR = check(TK::KW_RINDEX); advance();
        bool hp = match(TK::LPAREN);
        NodeList args;
        while (args.size() < 3 && !check(TK::RPAREN) && !check(TK::EOF_TOK) && !check(TK::SEMI)) {
            args.push_back(parseExpr());
            if (!match(TK::COMMA)) break;
        }
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>();
        n->kind = isR ? NK::RindexFunc : NK::IndexFunc;
        n->args = std::move(args); n->line = line; return n;
    }

    /* ── reverse ─────────────────────────────────────────────────────────── */
    if (check(TK::KW_REVERSE)) {
        advance();
        bool hp = match(TK::LPAREN);
        auto n = std::make_unique<Node>(); n->kind = NK::ReverseFunc; n->line = line;
        /* collect all args (array var, list, or scalar) */
        while (!check(TK::SEMI) && !check(TK::EOF_TOK) && !isModifier()) {
            if (hp && check(TK::RPAREN)) break;
            if (!hp && check(TK::RBRACE)) break; /* D190 */
            n->args.push_back(parseListOpArg(hp));
            if (!match(TK::COMMA)) break;
            if (check(TK::RPAREN)) break;   /* D366: trailing comma before the enclosing ')' */
        }
        if (hp) consume(TK::RPAREN, ")");
        return n;
    }

    /* ── map { BLOCK } LIST  or  map EXPR, LIST ─────────────────────────── */
    if (check(TK::KW_MAP) || check(TK::KW_GREP)) {
        bool isMap = check(TK::KW_MAP); advance();
        auto n = std::make_unique<Node>();
        n->kind = isMap ? NK::MapFunc : NK::GrepFunc; n->line = line;
        bool hp = match(TK::LPAREN);
        if (check(TK::LBRACE) && scanBraceHashLike()) {
            /* Single-expression `{ k => v }` with no statements — the
               map/grep hashref heuristic yields PAIRS via AnonHash
               (`map { $_ => 1 } @k`). Nested `{ {k=>$_} }` is a block
               whose inner brace is still a constructor (parseStmt). */
            n->left = parsePrimary();
        } else if (check(TK::LBRACE)) {
            n->body = parseBlock();
        } else {
            /* Perl's `+{ ... }` block/hashref disambiguator: a leading `+`
               before the opening brace (e.g. `map +{ a => $_ }, @list`)
               forces a SINGLE hashref per element instead of the key/value
               PAIRS a bare `{ k => v }` block yields. Record it on n.ival so
               codegen pushes one scalar rather than the pairs. Without the
               mark, parseUnary's no-op unary-plus strips the `+`, the body
               parses to AnonHash, and the map pairs path (which keys only on
               AnonHash) double-counts every element. */
            bool plusHashref = check(TK::PLUS) && peek(1).kind == TK::LBRACE;
            if (plusHashref) advance();  /* consume the disambiguating '+' */
            n->left = parseExpr();        /* expr form: map EXPR, LIST */
            if (plusHashref) n->ival = 1;
        }
        match(TK::COMMA);
        /* parse the input list (array, range, or explicit list) */
        while (!check(TK::SEMI) && !check(TK::EOF_TOK) && !isModifier()) {
            if (hp && check(TK::RPAREN)) break;
            if (!hp && check(TK::RBRACE)) break; /* D190 */
            n->args.push_back(parseListOpArg(hp));
            /* `=>` (fat arrow) is just a quoted comma in a list context, so it
               is a valid LIST separator here the same way COMMA is —
               `map {..} split m// => shift @ARGV`. A bare COMMA match alone
               left the `=>` dangling (parse error "unexpected '=>'"). */
            if (match(TK::COMMA) || match(TK::FATARROW)) {
                /* D366: a trailing comma before the enclosing ')' — e.g.
                   `join(",", map {..} @x, )` (CPAN::Distribution's
                   `join(" ", map {Cls->m($_)} @list, )`) — ends the LIST; the
                   ')' belongs to the caller. Only the post-comma case breaks
                   here, so a list-less `map {B} )` still errors like perl. */
                if (check(TK::RPAREN)) break;
                continue;
            }
            break;
        }
        if (hp) consume(TK::RPAREN, ")");
        return n;
    }

    /* Bare /regex/ outside split/binding — match against $_ */
    if (check(TK::REGEX)) {
        std::string txt = cur().text; advance();
        size_t sep = txt.find('\x01');
        std::string pat = txt.substr(0, sep);
        std::string flags = (sep != std::string::npos) ? txt.substr(sep + 1) : "";
        if (NodePtr interp = interpRegexPattern(pat, line, flags)) {
            auto n = std::make_unique<Node>(); n->kind = NK::RegexMatchInterp;
            n->line = line;
            n->left = makeScalar("_", line);
            n->right = std::move(interp);
            n->name = flags;
            n->ival = 0;
            return n;
        }
        auto n = std::make_unique<Node>(); n->kind = NK::RegexMatch; n->line = line;
        n->left = makeScalar("_", line);
        n->sval = pat;
        n->name = flags;
        n->ival = 0;
        return n;
    }

    /* qr/pat/flags — compiled-regex VALUE (real perl's qr//) */
    if (check(TK::QR)) {
        std::string txt = cur().text; advance();
        size_t sep = txt.find('\x01');
        auto n = std::make_unique<Node>(); n->kind = NK::QrRegex; n->line = line;
        n->sval = txt.substr(0, sep);
        n->name = (sep != std::string::npos) ? txt.substr(sep + 1) : "";
        if (NodePtr interp = interpRegexPattern(n->sval, line, n->name)) {
            n->right = std::move(interp);   /* pattern built at runtime */
        }
        return n;
    }
    /* Bare s/// — substitute on $_ */
    if (check(TK::SUBST)) {
        std::string txt = cur().text; advance();
        size_t s1 = txt.find('\x01'), s2 = txt.find('\x01', s1 + 1);
        auto n = std::make_unique<Node>(); n->kind = NK::RegexSubst; n->line = line;
        n->left = makeScalar("_", line);
        n->sval = txt.substr(0, s1);
        n->name = txt.substr(s1 + 1, s2 - s1 - 1) + "\x01" + txt.substr(s2 + 1);
        /* D258: expression-level bare s/// (Pod::Text::wrap's
           `s/^(.{0,$width})//`) must interpolate like `$x =~ s///`.
           The statement form already did. */
        if (NodePtr interp = interpRegexPattern(n->sval, line, txt.substr(s2 + 1)))
            n->right = std::move(interp);
        return n;
    }
    /* Bare tr/// — translate on $_ */
    if (check(TK::TR)) {
        std::string txt = cur().text; advance();
        auto n = std::make_unique<Node>(); n->kind = NK::TrOp; n->line = line;
        n->left = makeScalar("_", line);
        n->sval = txt;
        return n;
    }

    /* splice(@arr, off[, len[, repl...]])  /  splice(@{EXPR}, ...) */
    if (check(TK::KW_SPLICE)) {
        advance();
        bool hp = match(TK::LPAREN);
        consume(TK::ARRAY, "@");
        auto n = std::make_unique<Node>(); n->kind = NK::SpliceFunc; n->line = line;
        if (check(TK::LBRACE)) {
            advance();
            n->left = parseExpr();
            consume(TK::RBRACE, "}");
        } else if (check(TK::SCALAR)) {
            advance();
            std::string nm = cur().text; advance();
            n->left = makeScalar(nm, line);
        } else {
            n->name = cur().text; advance();
        }
        while (!check(TK::SEMI) && !check(TK::EOF_TOK) && !isModifier()) {
            /* D226: `splice(@$t, $i, 1 => splice(...))` — `=>` is a comma.
               Pod::Simple.pm uses that with a comment between the 1 and
               the fat arrow. Stop before a closing paren so it stays for
               the caller. */
            if (!(match(TK::COMMA) || match(TK::FATARROW))) break;
            if (check(TK::RPAREN)) break;
            if (check(TK::SEMI) || check(TK::EOF_TOK)) break;
            if (!hp && check(TK::RBRACE)) break; /* D190 */
            n->args.push_back(parseListOpArg(hp));
        }
        if (hp) consume(TK::RPAREN, ")");
        return n;
    }

    /* system(CMD) / system(LIST) — extra args after the first (and a
       flattened array) are LIST-form, no shell. */
    if (check(TK::KW_SYSTEM)) {
        advance();
        bool hp = match(TK::LPAREN);
        auto n = std::make_unique<Node>(); n->kind = NK::SystemFunc; n->line = line;
        if (check(TK::LBRACE)) {   /* #11: system { PROG } LIST */
            advance();
            n->right = parseExpr();
            consume(TK::RBRACE, "}");
            n->sval = "indirect";
        }
        if (!(hp && check(TK::RPAREN)) && !check(TK::SEMI) && !check(TK::EOF_TOK)
            && !isModifier()) {
            n->left = parseListOpArg(hp);
            while (match(TK::COMMA)) {
                if (hp && check(TK::RPAREN)) break;
                if (check(TK::SEMI) || check(TK::EOF_TOK) || isModifier()) break;
                if (!hp && check(TK::RBRACE)) break; /* D190 */
                n->args.push_back(parseListOpArg(hp));
            }
        }
        if (hp) consume(TK::RPAREN, ")");
        return n;
    }

    /* die / warn in expression context (e.g. open(...) or die "msg") */
    if (check(TK::KW_DIE) || check(TK::KW_WARN)) {
        bool isDie = check(TK::KW_DIE); advance();
        bool hp = match(TK::LPAREN);
        NodePtr msg;
        if (!check(TK::SEMI) && !check(TK::EOF_TOK) && !check(TK::RBRACE) && !(hp && check(TK::RPAREN)))
            msg = parseExpr();
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>();
        n->kind = isDie ? NK::DieStmt : NK::WarnStmt; n->line = line;
        n->left = std::move(msg);
        return n;
    }

    /* ── filesystem ops ─────────────────────────────────────────────────── */
    if (check(TK::KW_CHDIR)) {
        advance(); bool hp = match(TK::LPAREN);
        auto path = parseListOpArg(hp); if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::ChdirFunc; n->line = line;
        n->left = std::move(path); return n;
    }
    if (check(TK::KW_MKDIR)) {
        advance(); bool hp = match(TK::LPAREN);
        auto path = parseListOpArg(hp);
        NodePtr mode;
        if (match(TK::COMMA) && !check(TK::RPAREN)) mode = parseListOpArg(hp);
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::MkdirFunc; n->line = line;
        n->left = std::move(path); n->right = std::move(mode); return n;
    }
    if (check(TK::KW_RMDIR)) {
        advance(); bool hp = match(TK::LPAREN);
        auto path = parseListOpArg(hp); if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::RmdirFunc; n->line = line;
        n->left = std::move(path); return n;
    }
    if (check(TK::KW_RENAME)) {
        advance(); bool hp = match(TK::LPAREN);
        auto oldp = parseListOpArg(hp); match(TK::COMMA); auto newp = parseListOpArg(hp);
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::RenameFunc; n->line = line;
        n->left = std::move(oldp); n->right = std::move(newp); return n;
    }
    if (check(TK::KW_CHMOD)) {
        advance(); bool hp = match(TK::LPAREN);
        auto mode = parseListOpArg(hp);
        auto n = std::make_unique<Node>(); n->kind = NK::ChmodFunc; n->line = line;
        n->left = std::move(mode);
        while (match(TK::COMMA)) {
            if (hp && check(TK::RPAREN)) break;
            if (check(TK::SEMI) || check(TK::EOF_TOK)) break;
            if (!hp && check(TK::RBRACE)) break; /* D190 */
            n->args.push_back(parseListOpArg(hp));
        }
        if (hp) consume(TK::RPAREN, ")");
        return n;
    }

    /* ── directory I/O ───────────────────────────────────────────────────── */
    if (check(TK::KW_OPENDIR)) {
        advance(); bool hp = match(TK::LPAREN);
        /* opendir(my $dh, path) or opendir(DH, path) */
        std::string dhVar;
        /* `opendir my ($dh), $dir` — the parens are the my-list form.
           Pod::Simple::Search uses it. */
        if (check(TK::KW_MY)) {
            advance();
            bool parenDh = match(TK::LPAREN);
            consume(TK::SCALAR, "$");
            dhVar = cur().text;
            advance();
            if (parenDh) consume(TK::RPAREN, ")");
        }
        else if (check(TK::SCALAR)) { advance(); dhVar = cur().text; advance(); }
        else { dhVar = cur().text; advance(); } /* bare DH ident */
        match(TK::COMMA);
        auto path = parseListOpArg(hp); if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::OpendirFunc; n->line = line;
        n->name = dhVar; n->left = std::move(path); return n;
    }
    if (check(TK::KW_READDIR)) {
        advance(); bool hp = match(TK::LPAREN);
        std::string dhVar;
        if (check(TK::SCALAR)) { advance(); dhVar = cur().text; advance(); }
        else { dhVar = cur().text; advance(); }
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::ReaddirFunc; n->line = line;
        n->name = dhVar; return n;
    }
    if (check(TK::KW_CLOSEDIR)) {
        advance(); bool hp = match(TK::LPAREN);
        std::string dhVar;
        if (check(TK::SCALAR)) { advance(); dhVar = cur().text; advance(); }
        else { dhVar = cur().text; advance(); }
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::ClosedirFunc; n->line = line;
        n->name = dhVar; return n;
    }

    /* seek($fh, offset, whence) */
    if (check(TK::KW_SEEK)) {
        advance(); bool hp = match(TK::LPAREN);
        auto fh = parseListOpArg(hp); consume(TK::COMMA, ",");
        auto off = parseListOpArg(hp); consume(TK::COMMA, ",");
        auto wh = parseListOpArg(hp);
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::SeekFunc; n->line = line;
        n->args.push_back(std::move(fh));
        n->args.push_back(std::move(off));
        n->args.push_back(std::move(wh));
        return n;
    }

    /* tell($fh) */
    if (check(TK::KW_TELL)) {
        advance(); bool hp = match(TK::LPAREN);
        auto fh = parseFhArg(hp);
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::TellFunc; n->line = line;
        n->left = std::move(fh); return n;
    }

    /* binmode($fh[, $layer]) */
    if (check(TK::KW_BINMODE)) {
        advance(); bool hp = match(TK::LPAREN);
        auto fh = parseFhArg(hp);
        NodePtr layer;
        if (match(TK::COMMA) || match(TK::FATARROW)) layer = parseListOpArg(hp);   /* D299f: => */
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::BinmodeFunc; n->line = line;
        n->left = std::move(fh); n->right = std::move(layer); return n;
    }

    /* stat(EXPR) — File::stat overrides CORE::stat after `use File::stat` */
    if (check(TK::KW_STAT)) {
        advance(); bool hp = match(TK::LPAREN);
        /* #11: a named unary; no operand is $_ (`my @d = stat;`) */
        NodePtr path = hp ? (check(TK::RPAREN) ? makeScalar("_", line) : parseExpr())
                          : parseNamedUnaryArg(false, line);
        if (hp) consume(TK::RPAREN, ")");
        const std::string *itSt = resolveImport("stat");
        if (itSt && *itSt == "File::stat::stat") {
            auto n = std::make_unique<Node>(); n->kind = NK::Call; n->line = line;
            n->name = "File::stat::stat";
            n->args.push_back(std::move(path));
            return n;
        }
        auto n = std::make_unique<Node>(); n->kind = NK::StatFunc; n->line = line;
        n->left = std::move(path); return n;
    }

    /* lstat(EXPR) */
    if (check(TK::KW_LSTAT)) {
        advance(); bool hp = match(TK::LPAREN);
        /* #11: a named unary; no operand is $_ (`my @d = stat;`) */
        NodePtr path = hp ? (check(TK::RPAREN) ? makeScalar("_", line) : parseExpr())
                          : parseNamedUnaryArg(false, line);
        if (hp) consume(TK::RPAREN, ")");
        const std::string *itLs = resolveImport("lstat");
        if (itLs && *itLs == "File::stat::lstat") {
            auto n = std::make_unique<Node>(); n->kind = NK::Call; n->line = line;
            n->name = "File::stat::lstat";
            n->args.push_back(std::move(path));
            return n;
        }
        auto n = std::make_unique<Node>(); n->kind = NK::LstatFunc; n->line = line;
        n->left = std::move(path); return n;
    }

    /* glob(PATTERN) or <PATTERN> */
    if (check(TK::KW_GLOB)) {
        advance(); bool hp = match(TK::LPAREN);
        auto pat = parseExpr();
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::GlobFunc; n->line = line;
        n->left = std::move(pat); return n;
    }

    /* read($fh, $buf, $n [, $offset]) */
    if (check(TK::KW_READ)) {
        advance(); bool hp = match(TK::LPAREN);
        auto fh = parseListOpArg(hp); match(TK::COMMA);
        auto buf = parseListOpArg(hp); match(TK::COMMA);
        auto nb  = parseListOpArg(hp);
        NodePtr off;
        if (match(TK::COMMA)) off = parseListOpArg(hp);
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::ReadFunc; n->line = line;
        n->args.push_back(std::move(fh));
        n->args.push_back(std::move(buf));
        n->args.push_back(std::move(nb));
        if (off) n->args.push_back(std::move(off));
        return n;
    }

    /* fileno($fh) */
    if (check(TK::KW_FILENO)) {
        advance(); bool hp = match(TK::LPAREN);
        auto fh = parseFhArg(hp);
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::FilenofFunc; n->line = line;
        n->left = std::move(fh); return n;
    }

    /* truncate($fh_or_path, $len) */
    if (check(TK::KW_TRUNCATE)) {
        advance(); bool hp = match(TK::LPAREN);
        auto fh = parseListOpArg(hp); match(TK::COMMA);
        auto len = parseListOpArg(hp);
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::TruncateFunc; n->line = line;
        n->left = std::move(fh); n->right = std::move(len); return n;
    }

    /* each %hash / each %$ref — hash iteration over named hash or hash ref */
    if (check(TK::KW_EACH)) {
        advance(); bool hp = match(TK::LPAREN);
        if (!check(TK::HASH)) throw std::runtime_error(parseErrPrefix(line) + "each: expected %hash or %$ref");
        advance(); /* % */
        /* `each %$ref` — hash deref: `$ref` is a scalar holding a hash ref.
           `each %hash` — named hash. */
        std::string nm;
        bool isDeref = false;
        if (check(TK::LBRACE)) {
            /* each %{expr} — hash-block deref: the block evaluated to a scalar
               holding a hash ref (CoreList.pm's `each %{$version{$_}}`).
               Parsed standalone into an EachFunc whose codegen emits the
               expr via emitExpr. */
            advance(); /* { */
            auto n2 = std::make_unique<Node>();
            n2->kind = NK::EachFunc; n2->line = line; n2->sval = "deref";
            n2->left = parseExpr();
            consume(TK::RBRACE, "}");
            if (hp) consume(TK::RPAREN, ")");
            return n2;
        }
        if (check(TK::SCALAR)) {
            advance(); /* $ */
            nm = cur().text; advance();
            isDeref = true;
        } else {
            nm = cur().text; advance();
        }
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::EachFunc; n->line = line;
        n->name = nm;
        if (isDeref) n->sval = "deref";
        return n;
    }

    /* pos($str) or pos */
    if (check(TK::KW_POS)) {
        /* `pos = EXPR` — assignment to the special variable (Mojo::JSON's
           `pos = $pos + pos($str);` in the surrogate-pair path). Bareword
           `pos` is tied to `$_` (the last matched string), exactly what
           bareword `pos()` reads, so the set goes through the same target.
           Mark the node as a set (sval "set") and carry EXPR in n.left;
           codegen stores it onto $_ and yields EXPR (the assigned value —
           unused on JSON.pm's `or ... , _throw` path, but the standard
           assignment semantics). `pos($str)` / `pos`-with-arg keep the
           read path below. */
        if (pos_ + 1 < toks_.size() && toks_[pos_ + 1].kind == TK::ASSIGN) {
            advance(); /* pos */
            advance(); /* = */
            auto n = std::make_unique<Node>(); n->kind = NK::PosFunc; n->line = line;
            n->sval = "set";
            n->left = parseLowNot();
            return n;
        }
        advance(); bool hp = match(TK::LPAREN);
        NodePtr arg;
        /* #11: a named unary — `pos $glob == length $glob` is
           pos($glob) == length($glob) (TAP::Parser::Scheduler looped) */
        if (hp) { if (!check(TK::RPAREN)) arg = parseExpr(); }
        else arg = parseNamedUnaryArg(false, line);
        if (hp) consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::PosFunc; n->line = line;
        if (arg) n->left = std::move(arg); return n;
    }

    /* redo */
    if (check(TK::KW_REDO)) {
        advance();
        auto n = std::make_unique<Node>(); n->kind = NK::Redo; n->line = line;
        return n;
    }

    /* unshift as expression (returns new count) — same parse as statement,
       including @$ref / @{EXPR} */
    if (check(TK::KW_UNSHIFT)) {
        return parseUnshift();
    }

    /* anonymous hash ref:  { key => val, ... } */
    if (check(TK::LBRACE)) {
        advance();
        NodeList elems;
        while (!check(TK::RBRACE) && !check(TK::EOF_TOK)) {
            elems.push_back(parseExpr());
            if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
        }
        consume(TK::RBRACE, "}");
        auto n = std::make_unique<Node>(); n->kind = NK::AnonHash;
        n->args = std::move(elems); n->line = line;
        return n;
    }

    /* parenthesised expression or list — FATARROW (=>) acts as COMMA.
       D95: a single-element `(expr)` is kept as ArrayLit (not unwrapped)
       so `(f()) x N` is recognized as list-repetition (left is ArrayLit).
       Bare `f() x N` stays a Call left-operand and is string-repetition.
       Scalar context of ArrayLit is handled at assign/use sites (last elem). */
    if (check(TK::LPAREN)) {
        advance();
        if (check(TK::RPAREN)) { advance(); auto n = std::make_unique<Node>(); n->kind = NK::ArrayLit; n->line = line; return n; }
        auto inner = parseExpr();
        NodeList elems; elems.push_back(std::move(inner));
        while (match(TK::COMMA) || match(TK::FATARROW)) {
            if (check(TK::RPAREN)) break;
            elems.push_back(parseExpr());
        }
        consume(TK::RPAREN, ")");
        auto n = std::make_unique<Node>(); n->kind = NK::ArrayLit;
        n->args = std::move(elems); n->line = line;
        return n;
    }

    /* function call or bare identifier */
    if (check(TK::IDENT)) {
        std::string nm = cur().text; advance();
        /* bare word string comparison ops handled in parseCmp */
        if (check(TK::FATARROW)) return makeStr(nm, line);
        /* D299h: indirect object `new ClassName [ARGS]` (`new IO::File`,
           `new Getopt::Long::Parser`): ClassName->new(ARGS) */
        if (nm == "new" && check(TK::IDENT) && !inKeyContext_ &&
            (cur().text.find("::") != std::string::npos || isupper((unsigned char)cur().text[0])) &&
            peek(1).kind != TK::FATARROW && peek(1).kind != TK::ARROW && peek(1).kind != TK::COMMA) {
            std::string cls = cur().text; advance();
            auto n = std::make_unique<Node>(); n->kind = NK::MethodCall;
            n->sval = "new"; n->left = makeStr(cls, line); n->line = line;
            if (match(TK::LPAREN)) {
                while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
                    n->args.push_back(parseAssign());
                    if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
                }
                consume(TK::RPAREN, ")");
            } else {
                while (!check(TK::SEMI) && !check(TK::RPAREN) && !check(TK::RBRACE) &&
                       !check(TK::RBRACKET) && !check(TK::EOF_TOK) && !isModifier() &&
                       !check(TK::KW_OR) && !check(TK::KW_AND) && !check(TK::OR2) && !check(TK::AND2)) {
                    n->args.push_back(parseAssign());
                    if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
                }
            }
            return n;
        }
        /* D116: __PACKAGE__/__LINE__ resolve to compile-time constants —
           checked after the FATARROW auto-quote rule above (real Perl:
           `__PACKAGE__ => 1` auto-quotes to the literal string
           "__PACKAGE__", same as any other bareword there — verified
           directly) but before the ARROW check below, since
           `__PACKAGE__->method(...)` (a very common OO constructor
           idiom) needs the resolved package name as the invocant, not
           the literal 10-character string "__PACKAGE__". __FILE__
           needs the compiling source filename, which the parser doesn't
           track (only codegen's sourceFile_ does) — represented as an
           ordinary NK::Call so codegen can resolve it, intercepted
           early in emitCall specifically so it doesn't fall through to
           the generic "undefined sub" die (D113) the way an actually
           unknown bareword would. __SUB__ (reference to the currently-
           executing sub) is deliberately NOT handled here — harder,
           needs codegen support for a reference to the current
           closure's captures, not just a constant substitution; see
           TESTS.md D116. */
        /* inKeyContext_ (a bareword hash subscript, $h{__PACKAGE__}) also
           auto-quotes, same as FATARROW — verified directly against
           real Perl: $h{__PACKAGE__} reads back the literal string key
           "__PACKAGE__", not the resolved package name. */
        if (!inKeyContext_ && nm == "__PACKAGE__") return makeStr(currentPackage_, line);
        if (!inKeyContext_ && nm == "__LINE__") {
            auto n = std::make_unique<Node>(); n->kind = NK::IntLit;
            n->ival = line; n->line = line;
            return n;
        }
        if (!inKeyContext_ && nm == "__FILE__") {
            auto n = std::make_unique<Node>(); n->kind = NK::Call;
            n->name = nm; n->line = line;
            return n;
        }
        /* D124: __SUB__ — reference to the currently-executing sub. Inside
           a closure body this must be the RUNNING closure object itself
           (carrying its captures), which only the runtime knows; in a
           named sub it's that sub's own code ref. Both resolve in codegen
           (emitCall intercepts the name before the undefined-sub die,
           exactly like __FILE__); at file scope it's undef. */
        if (!inKeyContext_ && nm == "__SUB__") {
            auto n = std::make_unique<Node>(); n->kind = NK::Call;
            n->name = nm; n->line = line;
            return n;
        }
        /* #11: `BLOCK_SIZE->($n)` — a known sub before `->(` is called
           first, then its result is called (perl's rule for a sub that
           exists when the code is compiled); `Class->method` stays a
           class name. A bareword sub before `->method` (no parens, e.g.
           `curfile->sibling`, `myfunc->meth`) is also called first and
           the method dispatched on its result — perl prefers the sub over
           a same-named package here (verified: a name that is both a sub
           and a package dispatches the sub). */
        if (check(TK::ARROW) && (peek(1).kind == TK::LPAREN || peek(1).kind == TK::LBRACE ||
                                 peek(1).kind == TK::LBRACKET ||
                                 peek(1).kind == TK::IDENT)) {   /* also `CONST->{k}` / `->[i]` */
            const std::string *imp = resolveImport(nm);
            std::string q = imp ? *imp : nm.find("::") != std::string::npos ? nm
                                       : currentPackage_ + "::" + nm;
            if (declaredSubs_.count(q) || (!imp && declaredSubs_.count("main::" + nm))) {
                auto n = std::make_unique<Node>(); n->kind = NK::Call;
                n->name = imp ? *imp : nm; n->args = NodeList{}; n->line = line;
                return n;
            }
        }
        if (check(TK::ARROW)) return makeStr(nm, line);
        /* Prototype-aware call: () constant-like, &@ block form. */
        if (const std::string *pr = lookupProto(nm)) {
            if (pr->empty()) {
                /* sub foo () — bare foo is a call, foo() too. */
                if (match(TK::LPAREN)) consume(TK::RPAREN, ")");
                auto n = std::make_unique<Node>(); n->kind = NK::Call;
                const std::string *iit = resolveImport(nm);
                n->name = (iit != nullptr) ? *iit : nm;
                n->line = line; n->sval = *pr; n->ival = 0;
                return n;
            }
            if ((*pr)[0] == '&' && check(TK::LBRACE))
                return parseAmpBlockCall(nm, *pr, line);
        }
        if (check(TK::LPAREN)) return parseCall(nm, line);
        /* check constant map so bare NAME resolves without parens.
           D195: `::NAME` lexes as main::NAME. A main-script `use constant`
           is stored under the bare name. */
        {
            std::string ck = nm;
            if (!constMap_.count(ck) && ck.rfind("main::", 0) == 0) {
                std::string bare = ck.substr(6);
                if (bare.find("::") == std::string::npos && constMap_.count(bare))
                    ck = bare;
            }
            auto cit = constMap_.find(ck);
            if (cit != constMap_.end()) {
                return cit->second->clone();  /* pre-parsed AST node (cloned for reuse) */
            }
        }
        /* Bare filehandle (open LOG; print {LOG}) — not a sub call. */
        if (knownBareFH_.count(nm) ||
            nm == "STDOUT" || nm == "STDERR" || nm == "STDIN") {
            auto t = std::make_unique<Node>(); t->kind = NK::Typeglob;
            t->name = nm; t->line = line;
            return t;
        }
        /* D36: bareword call without parens — croak "msg", foo $x, bar 1, 2
           Also: bareword at end of expression (e.g. `my $y = mysub;`) is a
           call with no args — real Perl treats barewords as sub calls when
           the name matches a known sub, and errors otherwise. */
        /* #11: `BEGIN { *DEBUG = sub () {0} }` — an empty prototype takes
           no arguments: `DEBUG + 1` is DEBUG() + 1, `DEBUG > 4` a compare */
        if (beginGlobConsts_.count(nm.find("::") != std::string::npos ? nm
                                   : currentPackage_ + "::" + nm) &&
            !check(TK::LPAREN) && !check(TK::FATARROW) && !inKeyContext_) {
            auto n = std::make_unique<Node>(); n->kind = NK::Call;
            n->name = nm; n->args = NodeList{}; n->line = line; n->ival = 1;
            return n;
        }
        if (looksLikeBareCallArg()) {
            return parseBareCall(nm, line);
        }
        /* D323: a DECLARED sub followed by a bareword IDENT is a bareword
           call: `md5_sum encode('UTF-8', $x)` (Mojolicious::Plugin::
           EPLRenderer's _render). bareCallArgStarts deliberately excludes
           IDENT (the `print FOO bar` string style), and the D36 switch
           below treats IDENT-after as "the bareword is a string", so this
           shape used to parse as the STRING "md5_sum" with `encode(...)`
           left over — a silent misparse at statement level (the assignment
           got the literal name), a hard "expected : but got 'encode'"
           inside a ternary. Real perl 5.44 verified: with foo a declared
           sub, `foo bar`, `foo bar()` and `foo + bar` all evaluate as
           foo(bar()) — the trailing bareword is a zero-arg call.
           declaredSubs_ is fully populated by the pre-pass at the top of
           parse, so forward references are covered too. */
        if (check(TK::IDENT)) {
            const std::string *impD = resolveImport(nm);
            std::string q = impD ? *impD
                          : nm.find("::") != std::string::npos ? nm
                          : currentPackage_ + "::" + nm;
            if (declaredSubs_.count(q) ||
                (!impD && declaredSubs_.count("main::" + nm)) ||
                /* D323b: a native module's imported function is a call too —
                   `md5_sum encode('UTF-8', $x)` (EPLRenderer). recordNativeUse
                   registers imports ONLY in g_nativeDefined/g_nativeTarget
                   (not the parser's importMap_), so resolveImport is null and
                   the D154 block above skips; without this, D228's native
                   check below fires and emits a ZERO-ARG call, leaving the
                   `encode(...)` argument as a stray statement (the assignment
                   silently got md5_sum()'s value). Same set D228 consults. */
                (nativeDefined_ && nativeDefined_->count(currentPackage_ + "::" + nm)))
                return parseBareCall(nm, line);
        }
        /* In key context (hash subscript), barewords are strings */
        if (inKeyContext_) {
            return makeStr(nm, line);
        }
        /* D154: an imported function name is a call, never a bareword
           string: `BOLD RED "x"` nests (BOLD(RED("x"))) and `BOLD . "x"` is
           BOLD() . "x". `NAME => v` stays a string key. */
        {
            const std::string *imp = resolveImport(nm);
            if (imp && !check(TK::FATARROW)) {
                if (check(TK::IDENT) && !isCmpOpWord(cur().text) &&
                    peek(1).kind != TK::FATARROW)
                    return parseBareCall(nm, line);
                auto n = std::make_unique<Node>(); n->kind = NK::Call;
                n->name = *imp; n->line = line; n->ival = 0;
                return n;
            }
        }
        /* D36: bareword at end of expression — only treat as sub call if NOT
           followed by a binary operator (eq, cmp, ==, etc.) or SEMI/RBRACE.
           Those indicate the bareword is a string operand, not a call. */
        {
            TK next = cur().kind;
            bool isBareCall = true;
            switch (next) {
            /* binary operators — bareword is a string operand */
            case TK::EQ: case TK::NE: case TK::LT: case TK::GT:
            case TK::LE: case TK::GE:
            case TK::STR_EQ: case TK::STR_NE: case TK::STR_LT: case TK::STR_GT:
            case TK::STR_LE: case TK::STR_GE:
            /* string/concat operators */
            case TK::DOT:
            /* arithmetic operators */
            case TK::PLUS: case TK::MINUS: case TK::STAR: case TK::SLASH:
            case TK::STAR_STAR: case TK::PERCENT:
            /* bitwise/logical operators */
            case TK::CARET: case TK::TILDE:
            case TK::LSHIFT: case TK::RSHIFT:
            /* assignment operators */
            case TK::ASSIGN: case TK::PLUS_ASSIGN: case TK::MINUS_ASSIGN:
            case TK::STAR_ASSIGN: case TK::SLASH_ASSIGN: case TK::DOT_ASSIGN:
            case TK::PERCENT_ASSIGN: case TK::POW_ASSIGN:
            case TK::OR_ASSIGN: case TK::AND_ASSIGN:
            case TK::DEFINED_OR_ASSIGN:
            case TK::X_ASSIGN:
            case TK::BITAND_ASSIGN: case TK::BITOR_ASSIGN: case TK::BITXOR_ASSIGN:
            case TK::LSHIFT_ASSIGN: case TK::RSHIFT_ASSIGN:
            /* low-precedence operators */
            case TK::KW_AND: case TK::KW_OR:
            case TK::AND: case TK::OR:
            /* defined-or */
            case TK::DEFINED_OR:
                isBareCall = false;
                break;
            /* SEMI, RBRACE, end of input — bareword IS at end of expression */
            case TK::SEMI: case TK::RBRACE: case TK::EOF_TOK:
                break;
            /* closers — bareword IS at end of expression */
            case TK::RPAREN: case TK::RBRACKET:
                break;
            /* FATARROW — already handled above (auto-quote) */
            /* ARROW — already handled above (package name) */
            /* IDENT — could be cmp operator or another bareword string */
            case TK::IDENT:
                /* In Perl, `foo bar` where both are barewords is a compile error
                   unless foo is a known sub. But we can't know at parse time.
                   Treat as string to avoid false sub calls. */
                isBareCall = false;
                break;
            default:
                /* Other tokens (STRING, INT, etc.) — bareword IS at end */
                break;
            }
            if (isBareCall) {
                /* importMap remap (same as parseBareCall): a name imported
                   from a native module (`use Fcntl qw(...)` → Fcntl::SEEK_
                   SET constant calls) resolves qualified here. A name NOT
                   imported that is followed by a list COMMA is a plain
                   bareword string in real Perl (print S_IRUSR, "," — real
                   prints the string; only `foo "arg"`-shaped calls with an
                   actual argument die "String found where operator
                   expected"). */
                const std::string *iit = resolveImport(nm);
                if (iit) {
                    auto n = std::make_unique<Node>(); n->kind = NK::Call;
                    n->name = *iit; n->args = NodeList{};
                    n->line = line;
                    n->ival = 1; /* bareword call */
                    return n;
                }
                if (cur().kind == TK::COMMA) {
                    /* D195: a qualified name is a sub call, not a bareword
                       string. `::ZIP_SIG,` is main::ZIP_SIG (a constant or
                       sub). Unqualified `print S_IRUSR, ","` stays a string
                       below. #11: so is a BEGIN glob-installed sub. */
                    if (nm.find("::") != std::string::npos ||
                        beginGlobSubs_.count(currentPackage_ + "::" + nm) ||
                        /* #11: a native module's imported function
                           (`print getcwd, "\n"` after `use Cwd`) */
                        (nativeDefined_ && nativeDefined_->count(currentPackage_ + "::" + nm))) {
                        auto n = std::make_unique<Node>(); n->kind = NK::Call;
                        n->name = nm; n->args = NodeList{}; n->line = line;
                        n->ival = 1;
                        return n;
                    }
                    /* Qualified all-caps names in the constant modules
                       (Fcntl::F_GETFD) are ALWAYS the constant call — no
                       import needed (real Perl's qualified constant form
                       bypasses the export list; the AUTOLOAD dies on
                       unknown names, same as the runtime helper does).
                       Everything else after a list comma is a bareword
                       string (print S_IRUSR, "," — real prints the
                       string). */
                    std::string bare = nm;
                    auto sc = bare.rfind("::");
                    bool constQual = false;
                    if (sc != std::string::npos) {
                        std::string pkg = bare.substr(0, sc);
                        bare = bare.substr(sc + 2);
                        if ((pkg == "Fcntl" || pkg == "POSIX" || pkg == "Errno")
                            && !bare.empty()) {
                            constQual = true;
                            for (char c : bare)
                                if (!isupper((unsigned char)c) && c != '_' &&
                                    !isdigit((unsigned char)c))
                                    { constQual = false; break; }
                        }
                        /* JSON::PP::true / JSON::PP::false (and the
                           JSON:: shorthand) — bareword constants, always
                           calls regardless of import, same reasoning as
                           the Fcntl/POSIX/Errno constants above (they're
                           the entire point of a name like `active =>
                           JSON::PP::true,`; auto-quoting them as the
                           literal string "JSON::PP::true" is silently
                           wrong, not a parse error, so this needs the
                           same always-a-call treatment). */
                        if ((pkg == "JSON::PP" || pkg == "JSON") &&
                            (bare == "true" || bare == "false"))
                            constQual = true;
                    }
                    if (constQual) {
                        auto n = std::make_unique<Node>(); n->kind = NK::Call;
                        n->name = nm; n->args = NodeList{}; n->line = line;
                        n->ival = 1;
                        return n;
                    }
                    return makeStr(nm, line);
                }
                auto n = std::make_unique<Node>(); n->kind = NK::Call;
                n->name = nm; n->args = NodeList{}; n->line = line;
                n->ival = 1; /* bareword call */
                return n;
            }
        }
        /* D228: `DEBUG and print` / `DEBUG or die`. A sub installed by
           BEGIN (`*DEBUG = sub () {0}`) is a call in real Perl, because
           BEGIN runs before the rest of the file is compiled. perlc
           parses the whole file first, so the name is not a known sub
           yet. Emit a call; codegen calls it only when a sub is
           actually installed, and otherwise keeps the bare word. */
        if (cur().kind == TK::KW_AND || cur().kind == TK::KW_OR ||
            beginGlobSubs_.count(nm.find("::") != std::string::npos ? nm
                                 : currentPackage_ + "::" + nm) ||   /* #11 */
            (nativeDefined_ && nm.find("::") == std::string::npos &&
             nativeDefined_->count(currentPackage_ + "::" + nm))) {   /* #11: `getcwd eq $x` */
            auto n = std::make_unique<Node>(); n->kind = NK::Call;
            const std::string *iit = resolveImport(nm);
            n->name = (iit ? *iit : nm);
            n->args = NodeList{}; n->line = line; n->ival = 1;
            return n;
        }
        /* bareword as string — real Perl may error on unknown barewords,
           but we accept them as strings for flexibility */
        return makeStr(nm, line);
    }

    throw std::runtime_error(parseErrPrefix(line) +
        "unexpected token '" + cur().text + "' (this may be due to advanced Perl syntax in an imported module)");
}

/* Tokens that can start a call argument after a bareword sub name.
   Deliberately excludes binary operators, SEMI, closers, FATARROW
   (hash key), and bare IDENT used as string (print FOO style is
   handled by print's own parser). Static so the hash-key-context
   branch (which has not advanced past the name yet) can ask about
   the NEXT token. */
static bool bareCallArgStarts(TK k) {
    switch (k) {
    case TK::STRING: case TK::INT: case TK::FLOAT:
    case TK::SCALAR: case TK::ARRAY: case TK::HASH:
    case TK::LPAREN: case TK::LBRACKET: case TK::LBRACE:
    case TK::KW_UNDEF: case TK::KW_SUB: case TK::REGEX: case TK::QWORDS:
    case TK::KW_NOT: case TK::NOT:
    case TK::PLUS: case TK::MINUS: case TK::PLUS_PLUS: case TK::MINUS_MINUS:
    case TK::KW_ABS: case TK::KW_INT: case TK::KW_SQRT:
    case TK::KW_UC: case TK::KW_LC: case TK::KW_UCFIRST: case TK::KW_LCFIRST:
    case TK::KW_CHR: case TK::KW_ORD: case TK::KW_HEX: case TK::KW_OCT:
    case TK::KW_LENGTH: case TK::KW_DEFINED: case TK::KW_REF:
    /* D314: `delete` starts an expression, so it can be a bareword
       call's argument: `url_unescape delete($self->{path})` (Mojo::Path's
       _parse). Without it the imported/native call parsed as 0-arg and the
       delete ran only for its side effect, losing its value. */
    case TK::KW_DELETE:
    case TK::KW_SHIFT: case TK::KW_POP: case TK::KW_KEYS: case TK::KW_VALUES:
    case TK::KW_JOIN: case TK::KW_SPLIT: case TK::KW_SORT:
    case TK::KW_MAP: case TK::KW_GREP: case TK::KW_REVERSE:
    case TK::KW_WANTARRAY: case TK::KW_CALLER: case TK::KW_TIME:
    case TK::KW_RAND: case TK::KW_SRAND: case TK::KW_SLEEP:
        return true;
    default:
        return false;
    }
}

bool Parser::looksLikeBareCallArg() const {
    return bareCallArgStarts(toks_[pos_].kind);
}

/* W23: inside a hash-key context (inKeyContext_), decide whether the
   current keyword token is a builtin followed by an argument starter —
   in which case it is a real builtin call used as the key expression
   ($h{lc $k}, map { $c{uc $_} = 1 }), not a string key ($h{keys},
   $h{shift}, $h{all} stay strings when nothing callable follows).
   Verified against real Perl: a bareword/keyword in {key} position is
   the literal key string only when the NEXT token is one of
   } , ; => — otherwise the bareword is parsed as an expression (a
   builtin call when it names one; a user-sub bareword call would also
   be tried by real Perl, but IDENT-that-isn't-a-builtin keeps the
   D136 string fallback here since we can't know user subs at parse
   time — unchanged behavior).
   cur() must be a keyword (KW_*) token when called. */
bool Parser::inKeyBuiltinFollowedByArg() const {
    TK k = toks_[pos_].kind;
    /* Only builtin-ish keywords take the call path. Statement keywords
       (my/our/if/while/return/...) and control flow never appear as
       callable key expressions in real Perl — leave those on the
       string-key path ($h{if} stays a string; real Perl deprecates
       but accepts bareword keys regardless). */
    bool isBuiltin;
    switch (k) {
    case TK::KW_SCALAR: case TK::KW_DEFINED: case TK::KW_UNDEF:
    case TK::KW_KEYS: case TK::KW_VALUES: case TK::KW_EACH:
    case TK::KW_EXISTS: case TK::KW_DELETE:
    case TK::KW_LENGTH: case TK::KW_SUBSTR: case TK::KW_JOIN:
    case TK::KW_SPLIT: case TK::KW_INDEX: case TK::KW_RINDEX:
    case TK::KW_UC: case TK::KW_LC: case TK::KW_UCFIRST: case TK::KW_LCFIRST:
    case TK::KW_REVERSE: case TK::KW_REF: case TK::KW_SPRINTF:
    case TK::KW_ABS: case TK::KW_INT: case TK::KW_SQRT:
    case TK::KW_CHR: case TK::KW_ORD: case TK::KW_HEX: case TK::KW_OCT:
    case TK::KW_MAP: case TK::KW_GREP: case TK::KW_SORT:
    case TK::KW_SHIFT: case TK::KW_POP:
    case TK::KW_WANTARRAY: case TK::KW_CALLER:
    case TK::KW_RAND: case TK::KW_SRAND: case TK::KW_TIME:
    case TK::KW_LOCALTIME: case TK::KW_GMTIME: case TK::KW_SLEEP:
    case TK::KW_ALARM: case TK::KW_CHDIR:
    case TK::KW_SUM: case TK::KW_MIN: case TK::KW_MAX:
    case TK::KW_FIRST: case TK::KW_ANY: case TK::KW_ALL:
    case TK::KW_NONE: case TK::KW_UNIQ: case TK::KW_REDUCE:
    case TK::KW_PACK: case TK::KW_UNPACK:
    case TK::KW_CHOMP: case TK::KW_CHOP:
    case TK::KW_POS:
    /* The IO/process/dir builtins below all have parsePrimary dispatches
       that are NOT guarded by inKeyContext_ (unlike push/unshift/print/
       say/printf, whose dispatches bail out in key context, so they must
       stay off this list), and real Perl parses `$h{stat(@_)}` /
       `$h{fileno($fh)}` / `$h{eof}`-with-args as the call, not a string
       key. KW_FILENO was the one blocking Mojo::Reactor::Poll's
       `$self->{io}{fileno($handle) // croak ...}` key ("expected } but
       got '('": the keyword fell to the string-key path below and the
       `(` was left unconsumed). */
    case TK::KW_EVAL: case TK::KW_BLESS:
    case TK::KW_OPEN: case TK::KW_CLOSE: case TK::KW_EOF:
    case TK::KW_UNLINK: case TK::KW_DIE: case TK::KW_WARN:
    case TK::KW_SPLICE: case TK::KW_SYSTEM:
    case TK::KW_MKDIR: case TK::KW_RENAME: case TK::KW_CHMOD:
    case TK::KW_OPENDIR: case TK::KW_READDIR: case TK::KW_CLOSEDIR:
    case TK::KW_SEEK: case TK::KW_TELL: case TK::KW_BINMODE:
    case TK::KW_STAT: case TK::KW_LSTAT: case TK::KW_GLOB:
    case TK::KW_READ: case TK::KW_FILENO: case TK::KW_TRUNCATE:
        isBuiltin = true;
        break;
    default:
        isBuiltin = false;
        break;
    }
    if (!isBuiltin) return false;
    /* An argument follows unless the next token closes the key or
       separates: } , ; => EOF. */
    TK nk = toks_[pos_ + 1 < toks_.size() ? pos_ + 1 : toks_.size() - 1].kind;
    switch (nk) {
    case TK::RBRACE: case TK::COMMA: case TK::SEMI:
    case TK::FATARROW: case TK::EOF_TOK:
        return false;
    default:
        return true;
    }
}

NodePtr Parser::parseBareCall(std::string name, int line) {
    /* D36: foo ARG, ARG2  — list-operator style, no parentheses.
       ival=1 marks bareword-style call (unknown name → compile error). */
    const std::string *it = resolveImport(name);
    if (it) name = *it;
    const std::string *pr = lookupProto(name);
    NodeList args;
    args.push_back(parseLowNot());
    while (match(TK::COMMA) || match(TK::FATARROW)) {
        if (check(TK::SEMI) || check(TK::EOF_TOK) || isModifier()) break;
        if (check(TK::RPAREN) || check(TK::RBRACE) || check(TK::RBRACKET)) break;
        args.push_back(parseLowNot());
    }
    if (pr) checkProtoArity(name, *pr, (int)args.size(), line);
    auto n = std::make_unique<Node>(); n->kind = NK::Call;
    n->name = name; n->args = std::move(args); n->line = line;
    n->ival = 1; /* bareword call */
    if (pr) n->sval = *pr;
    return n;
}

NodePtr Parser::parseCall(std::string name, int line) {
    /* remap imported short names to their qualified Module::name */
    const std::string *it = resolveImport(name);
    if (it) name = *it;
    const std::string *pr = lookupProto(name);
    consume(TK::LPAREN, "(");
    NodeList args;
    while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
        args.push_back(parseExpr());
        if (!match(TK::COMMA) && !match(TK::FATARROW)) break;
    }
    consume(TK::RPAREN, ")");
    if (pr) checkProtoArity(name, *pr, (int)args.size(), line);
    auto n = std::make_unique<Node>(); n->kind = NK::Call;
    n->name = name; n->args = std::move(args); n->line = line;
    n->ival = 0; /* parenthesized call */
    if (pr) n->sval = *pr;
    return n;
}

/* ── string interpolation ────────────────────────────────────────────────── */

/* D120: shared helper for parseStringInterp — consume one subscript
   group ('[' indices ']' or '{' keys '}') plus any further adjacent
   groups from `raw` starting at `i` (advanced past the close), and build
   the node the token-level parser produces for that shape:

   - nameRef form (bare array/hash ref, first subscript): ArrowDeref with
     the inner scalar in `left` (D63's single-deref semantics for
     $$name[i] / $$name{k}).
   - exprRef form (@{$r}[...], @$ref[...], @{[...]}[...]): ArraySlice /
     HashSlice with the derefed-ref expr in `left`.
   - nullptr: plain element forms — ArrayElem / HashElem on the named
     array/hash.

   Index/key expressions go through Lexer + parseExprFromTokens /
   parseExprListFromTokens, matching how the existing subscript paths in
   the scanner already do it. */
NodePtr Parser::parseSubscriptGroup(const std::string &raw, size_t &i, int line,
                                    const char *nameRef, bool isOpenBracket,
                                    NodePtr exprRef) {
    /* D120: consume one or more adjacent subscript groups from `raw`
       starting at `i`, building the node the token-level parser produces
       for the equivalent spelling:

       - exprRef form (@{$r}[...], @$ref[...], ${$r}{...}): the FIRST
         group is an ArraySlice / HashSlice with the derefed-ref expr in
         `left` (further adjacent groups don't occur without an explicit
         -> in real interpolation grammar — stop there).
       - nameRef form ($$name[0], $$name{k}, ${name}[0]): the first group
         is D63's single-deref element access — ArrowDeref("array"/"hash")
         with the inner scalar in `left` (NOT a slice: $$aref[0] is the
         one element ${$aref}[0]). Further adjacent groups chain as
         ArrowDeref on the previous result ($$aref[0][1] idiom), matching
         the existing $varname machinery below.

       Index/key expressions go through Lexer + parseExprListFromTokens,
       exactly like the existing scanner subscript paths. An unterminated
       group returns the base node unchanged (text stays literal). */
    const bool isExprRef = (exprRef != nullptr);
    NodePtr node = isExprRef ? std::move(exprRef)
                 : (nameRef ? makeScalar(nameRef, line) : nullptr);
    bool first = true;
    for (;;) {
        if (i >= raw.size() || (raw[i] != '[' && raw[i] != '{')) break;
        bool isArr = raw[i] == '[';
        char open = raw[i], close = (isArr) ? ']' : '}';
        i++;
        std::string inner;
        int depth = 1;
        while (i < raw.size() && depth > 0) {
            char c = raw[i];
            if (c == open) depth++;
            else if (c == close) { if (--depth == 0) { i++; break; } }
            inner += c; i++;
        }
        if (depth != 0) {
            /* unterminated: rewind consumed opener, keep node as-is */
            i--;
            break;
        }
        Lexer innerLex(inner);
        NodeList group;
        if (isArr) {
            auto itoks = innerLex.tokenize();
            group = Parser::parseExprListFromTokens(std::move(itoks));
        } else {
            /* Hash keys: real Perl bareword-quotes them inside {} — the
               working $varname{key} machinery in this scanner makes a Str
               for bare text and only re-lexes $/@-prefixed parts; mirror
               that (a bareword handed to parseExprListFromTokens would be
               a hard "String found where operator expected" parse error,
               since the token parser has no in-key context).

               D354: EXCEPT a qw(...) key list — "@{$r}{qw(a b)}" /
               "@{$r}{qw(a b), $x}" — which the manual comma-split below
               would treat as ONE literal key ("qw(a b)", so the slice read
               one nonexistent key and interpolated empty).  When the
               content is qw-LEADING, hand the whole inner to the lexer +
               parseExprListFromTokens exactly like the named @h{qw(a b)}
               path does (the lexer turns qw into a list token that expands
               to the individual keys, commas inside qw and all).  $/@/
               bareword-leading content keeps the comma-split (bareword
               keys are literalized there — this path's existing lenient
               behavior; perl itself rejects bareword keys inside a string
               slice).  A qw NOT leading (e.g. "{$x, qw(a b)}") still hits
               the comma-split and its qw part stays literal — a rare mix,
               left as-is. */
            size_t qs = 0;
            while (qs < inner.size() && (inner[qs]==' '||inner[qs]=='\t')) qs++;
            bool qwLeading = inner.size() - qs >= 3 &&
                             inner[qs]=='q' && inner[qs+1]=='w' &&
                             !isalnum((unsigned char)inner[qs+2]) &&
                             inner[qs+2] != '_' && inner[qs+2] != ' ' &&
                             inner[qs+2] != '\t';
            if (isExprRef && qwLeading) {   /* slice form only — $$name{qw(..)} (nameRef) keeps the comma-split below */
                Lexer ql(inner);
                auto qtoks = ql.tokenize();
                group = Parser::parseExprListFromTokens(std::move(qtoks));
            } else {
             size_t b = 0;
             while (b <= inner.size()) {
                size_t e = inner.find(',', b);
                if (e == std::string::npos) e = inner.size();
                std::string part = inner.substr(b, e - b);
                /* trim surrounding whitespace */
                size_t ps = 0, pe = part.size();
                while (ps < pe && (part[ps]==' '||part[ps]=='\t')) ps++;
                while (pe > ps && (part[pe-1]==' '||part[pe-1]=='\t')) pe--;
                part = part.substr(ps, pe - ps);
                NodePtr keyExpr;
                if (!part.empty() && (part[0] == '$' || part[0] == '@')) {
                    Lexer kl(part); auto ktoks = kl.tokenize();
                    group.push_back(Parser::parseExprFromTokens(std::move(ktoks)));
                } else if (part.empty()) {
                    group.push_back(makeStr("", line));
                } else {
                    group.push_back(litStr(stripInterpKeyQuotes(part), line));
                }
                if (e >= inner.size()) break;
                b = e + 1;
             }
            }
        }
        auto n = std::make_unique<Node>();
        if (isExprRef) {
            if (!first) break; /* slice root: one group only */
            n->kind = isArr ? NK::ArraySlice : NK::HashSlice;
            n->left = std::move(node);
            n->args = std::move(group);
        } else if (nameRef) {
            if (first) {
                /* D63 single-deref element access: ${name}[i] */
                n->kind = NK::ArrowDeref;
                n->sval = isArr ? "array" : "hash";
                n->left = std::move(node);
                n->right = group.empty() ? (NodePtr)makeInt(0, line)
                                         : std::move(group.front());
            } else {
                /* chained: $$aref[0][1] — implicit -> on the result */
                n->kind = NK::ArrowDeref;
                n->sval = isArr ? "array" : "hash";
                n->left = std::move(node);
                n->right = group.empty() ? (NodePtr)makeInt(0, line)
                                         : std::move(group.front());
            }
        } else {
            break;
        }
        n->line = line;
        /* A slice node must join its elements with $" like every other
           list-interpolation (the surrounding D73/@{expr} paths wrap
           theirs in JoinFunc; a bare slice node handed straight to the
           interpolation assembly is emitted as a ref, not its elements). */
        if (n->kind == NK::ArraySlice || n->kind == NK::HashSlice) {
            auto jn = std::make_unique<Node>();
            jn->kind = NK::JoinFunc;
            jn->left = makeScalar("\"", line);   /* D365: $" separator, not a literal */
            jn->args.push_back(std::move(n));
            jn->line = line;
            node = std::move(jn);
        } else {
            node = std::move(n);
        }
        first = false;
        if (i >= raw.size()) break;
    }
    if (!node)
        return makeScalar(nameRef ? nameRef : "aref", line);
    return node;
}

NodePtr Parser::parseStringInterp(const std::string &raw, int line, bool regexMode) {
    /* scan raw for $var / ${var} / $1-$9 / $@ / $0 / $arr[i] / $hash{k}
       and @arr and split into string + expression fragments */
    std::vector<NodePtr> parts;
    std::string cur_s;

    auto flush = [&]{ if (!cur_s.empty()) { parts.push_back(litStr(cur_s, line)); cur_s.clear(); } };

    /* A bracketed subscript is genuine only when the index between the
       brackets is a number (after trimming surrounding whitespace) or a
       sigil/`-`-prefixed expression (parsed below). Anything else — a
       glob/regex `[...]` bracket such as `\(\)` — is literal text, not an
       array subscript. Treating it as literal keeps interpolation of
       regex/glob patterns (e.g. File::GlobMapper) from crashing. */
    auto looksNumericSubscript = [](const std::string &s) {
        size_t b = 0, e = s.size();
        while (b < e && isspace((unsigned char)s[b])) b++;
        while (e > b && isspace((unsigned char)s[e-1])) e--;
        if (b == e) return true;              /* empty => index 0 */
        for (size_t k = b; k < e; k++)
            if (!isdigit((unsigned char)s[k])) return false;
        return true;
    };

    size_t i = 0;
    while (i < raw.size()) {
        /* D51: \x02 marks an escaped-literal $/@ (readString emits this
           instead of a bare $/@ for \$ and \@, precisely so this scan
           can tell an escaped literal apart from a real interpolation
           trigger — both would otherwise look identical, and e.g.
           "\$100" would have its "1" misread as the $1 capture
           variable). A plain backslash isn't used as the marker because
           it isn't unambiguous: "a\\$x" also produces a literal '\'
           immediately before a genuine, unescaped $x trigger. Append
           just the $/@ character itself and move on two positions. */
        if (raw[i] == '\x02' && i + 1 < raw.size()) {   /* #11: also \{ \[ \- \: */
            cur_s += raw[i+1];
            i += 2;
            continue;
        }
        /* D316: regex-pattern interpolation. A backslash-escaped \@ or \$
           is a LITERAL sigil — PCRE2 keeps the backslash and the sigil must
           NOT interpolate (e.g. Mojo::Loader's /^Can't locate \Q..\E in
           \@INC/). Double-quoted strings get this from the lexer's D51
           \x02 marker, but a regex pattern keeps its backslashes (the lexer
           passes every \X pair through verbatim), so detect the escape
           here. Only an ODD run of backslashes escapes the following char:
           a `\\` pair is a literal backslash, so `\\@arr` still
           interpolates @arr after the literal backslash. */
        if (regexMode && raw[i] == '\\') {
            size_t j = i;
            while (j < raw.size() && raw[j] == '\\') j++;
            if (((j - i) & 1) && j < raw.size() && (raw[j] == '$' || raw[j] == '@')) {
                /* escaped literal sigil: keep the backslashes for PCRE2,
                   emit the sigil as text, no interpolation. */
                for (size_t k = i; k <= j; k++) cur_s += raw[k];
                i = j + 1;
                continue;
            }
            /* even run (or a non-sigil after an odd run): the whole
               backslash run is literal; emit it and rescan the following
               char fresh, so `\\@arr` interpolates @arr and `\d` stays a
               PCRE2 class. */
            for (size_t k = i; k < j; k++) cur_s += raw[k];
            i = j;
            continue;
        }
        /* #11: "$@->{code}" / "$@->[0]" — an exception object's fields:
           parse `$@` plus its subscript chain as an expression */
        if (raw[i] == '$' && i + 3 < raw.size() && raw[i+1] == '@' && raw[i+2] == '-' &&
            raw[i+3] == '>' && i + 4 < raw.size() && (raw[i+4] == '{' || raw[i+4] == '[')) {
            size_t j = i + 2;
            std::string text = "$@";
            for (;;) {
                size_t k = j;
                if (k + 1 < raw.size() && raw[k] == '-' && raw[k+1] == '>') k += 2;
                else if (k == i + 2) break;
                if (k >= raw.size() || (raw[k] != '{' && raw[k] != '[')) break;
                char open = raw[k], close = open == '{' ? '}' : ']';
                int depth = 0;
                size_t e = k;
                for (; e < raw.size(); e++) {
                    if (raw[e] == open) depth++;
                    else if (raw[e] == close && --depth == 0) break;
                }
                if (e >= raw.size()) break;
                text += raw.substr(j, e + 1 - j);
                j = e + 1;
            }
            if (j > i + 2) {
                flush();
                Lexer lx(text);
                parts.push_back(Parser::parseExprFromTokens(lx.tokenize()));
                i = j;
                continue;
            }
        }
        /* $@ — eval error */
        if (raw[i] == '$' && i + 1 < raw.size() && raw[i+1] == '@') {
            flush();
            auto n = std::make_unique<Node>(); n->kind = NK::DollarAt; n->line = line;
            parts.push_back(std::move(n));
            i += 2; continue;
        }
        /* $. $, $\ $& $! $/ $] $| — special single-char vars. D175: $]
           (oldstyle decimal Perl version) was missing from this list
           entirely — found via a real /usr/bin/gprofng-display-html
           script's `version->parse("$]")->normal`. */
        if (raw[i] == '$' && i + 1 < raw.size()) {
            char nc = raw[i+1];
            /* D315: regex-pattern interpolation — `$` is the end-of-string
               anchor, so `$` + punctuation and the format special vars are
               literal text here (a double-quoted string keeps them as Perl's
               real special variables). Match/interp vars ($& $+ $0 $$ $#
               ${ $1-9 $name @arr) are untouched and still interpolate. */
            if (!regexMode) {
            if (nc == '.' || nc == ',' || nc == '!' || nc == '/' || nc == ']' || nc == '|' ||
                nc == '?' || nc == ')' || nc == '(' || nc == '<' || nc == '>') {   /* D299h: "$?"; #11: "$)" "$(" "$<" "$>" */
                flush();
                std::string vn(1, nc);
                parts.push_back(makeScalar(vn, line));
                i += 2; continue;
            }
            /* D299h: the format variables $~ $% $= $- $: $^ $^A $^L */
            {
                char n2 = i + 2 < raw.size() ? raw[i + 2] : 0;
                if (nc == '^' && (n2 == 'A' || n2 == 'L' || n2 == 'X' || n2 == 'O' || n2 == 'T' || n2 == 'W')) {   /* #11: also $^X $^O $^T $^W */
                    flush();
                    parts.push_back(makeScalar(std::string("^") + n2, line));
                    i += 3; continue;
                }
                if (nc == '~' || nc == '%' || nc == '=' ||
                    (nc == '-' && n2 != '[' && n2 != '>' && n2 != '{') ||
                    (nc == ':' && n2 != ':') ||
                    (nc == '^' && !isalpha((unsigned char)n2) && n2 != '_' && n2 != '{' && n2 != '[')) {
                    flush();
                    parts.push_back(makeScalar(std::string(1, nc), line));
                    i += 2; continue;
                }
            }
            }   /* end !regexMode (D315) */
            if (nc == '&') {
                flush();
                parts.push_back(makeScalar("&", line));
                i += 2; continue;
            }
            /* D80: $+{name} — named-capture hash element inside strings.
               Bare $+{name} already works via token-level parsePrimary;
               the interp scanner previously treated "$+" as non-alpha and
               left "$+{y}" as literal text. */
            if (nc == '+' && i + 2 < raw.size() && raw[i+2] == '{') {
                flush();
                i += 3; /* skip $+{ */
                std::string key;
                while (i < raw.size() && raw[i] != '}') key += raw[i++];
                if (i < raw.size()) i++; /* skip } */
                auto n = std::make_unique<Node>();
                n->kind = NK::HashElem; n->name = "+";
                n->left = litStr(key, line); n->line = line;
                parts.push_back(std::move(n));
                continue;
            }
            /* bare $+ — the last-paren-match special variable (distinct
               from %+'s named-capture hash just above). Found
               independently broken — even outside %+'s subscripted
               form — as a side effect of D175's $] investigation. */
            if (nc == '+') {
                flush();
                parts.push_back(makeScalar("+", line));
                i += 2; continue;
            }
        }
        /* $0 — program name */
        if (raw[i] == '$' && i + 1 < raw.size() && raw[i+1] == '0') {
            flush();
            parts.push_back(makeScalar("0", line));
            i += 2; continue;
        }
        /* $$ — PID special variable, or $$word — dereference of scalar
           $word (D59). No case above matched $ followed by a second $,
           so without this the first $ fell through to the plain-literal
           default at the bottom of this loop, and the second $ was then
           rescanned from scratch — landing on whatever *other* rule its
           own following character happened to match (e.g. a `.` right
           after produces $. the input-line-number variable instead:
           "file_$$.pl" garbled into "file_$0pl"). Mirrors the
           token-level parser's identical $$ handling for a bare
           expression (parsePrimary): $$ followed by a letter/underscore
           is a scalar deref (${$word}); anything else, including end of
           string, is the PID. Subscripted deref-in-a-string
           ($$ref[i]/$$ref{k}) is a separate, deeper, pre-existing gap —
           not fixed here, see TESTS.md. */
        if (raw[i] == '$' && i + 1 < raw.size() && raw[i+1] == '$') {
            flush();
            /* D257: `$$$name` is two derefs, same as the token parser.
               A non-name after the dollars stays the pid (`$$`), and
               any further '$' is rescanned. */
            int extra = 0;
            size_t j = i + 1;
            while (j < raw.size() && raw[j] == '$') { extra++; j++; }
            bool isIdent = j < raw.size() &&
                           (isalpha((unsigned char)raw[j]) || raw[j] == '_');
            if (isIdent) {
                i = j;
                std::string vname;
                while (i < raw.size() && (isalnum((unsigned char)raw[i]) || raw[i] == '_'))
                    vname += raw[i++];
                NodePtr base = makeScalar(vname, line);
                for (int k = 0; k < extra; k++) {
                    auto d = std::make_unique<Node>();
                    d->kind = NK::DerefScalar;
                    d->left = std::move(base);
                    d->line = line;
                    base = std::move(d);
                }
                /* D120: $$name[i] / $$name{k} — a subscript immediately
                   after a single deref means ${name}[i] / ${name}{k}.
                   Deeper `$$$name[i]` keeps the nested deref and leaves
                   the brackets as following text. */
                if (extra == 1 && i < raw.size() && (raw[i] == '[' || raw[i] == '{')) {
                    bool isArr = raw[i] == '[';
                    auto e = parseSubscriptGroup(raw, i, line, vname.c_str(), isArr);
                    parts.push_back(std::move(e));
                    continue;
                }
                parts.push_back(std::move(base));
            } else {
                i += 2;
                auto n = std::make_unique<Node>(); n->kind = NK::GetpidFunc; n->line = line;
                parts.push_back(std::move(n));
            }
            continue;
        }
        /* D110: $#arr / $#Pkg::arr — last index, interpolated as an
           expression (scalar(@arr) - 1), same shape the token-level
           parser produces (NK::ScalarFunc minus 1). Previously stayed
           literal text (true for bare names too). */
        if (raw[i] == '$' && i + 1 < raw.size() && raw[i+1] == '#' &&
            i + 2 < raw.size() && (isalpha((unsigned char)raw[i+2]) || raw[i+2] == '_')) {
            flush(); i += 2; /* skip $# */
            std::string vname;
            while (i < raw.size() && (isalnum((unsigned char)raw[i]) || raw[i] == '_')) vname += raw[i++];
            while (i + 1 < raw.size() && raw[i] == ':' && raw[i+1] == ':' &&
                   i + 2 < raw.size() && (isalpha((unsigned char)raw[i+2]) || raw[i+2] == '_')) {
                vname += raw[i++]; vname += raw[i++];
                while (i < raw.size() && (isalnum((unsigned char)raw[i]) || raw[i] == '_')) vname += raw[i++];
            }
             auto scNode = std::make_unique<Node>();
             scNode->kind = NK::ScalarFunc; scNode->name = vname; scNode->line = line;
             parts.push_back(makeBin("-", std::move(scNode), makeInt(1, line), line));
             continue;
         }
         /* D2xx: #$ref / $#{$ref} — "last index of an array reference" in
            interpolation. scalar(@$ref) - 1, the same ScalarFunc shape the
            token-level parser emits for the same construct. Previously the
            '#'}'/'$' stayed literal text and the following ref interpolated. */
         if (raw[i] == '$' && i + 1 < raw.size() && raw[i+1] == '#' &&
             i + 2 < raw.size() && (raw[i+2] == '$' || raw[i+2] == '{')) {
             flush();
             NodePtr deref;
             if (raw[i+2] == '{') {                    /* $#{$ref} */
                 int depth = 0; size_t j = i + 2;
                 for (; j < raw.size(); j++) {
                     if (raw[j] == '{') depth++;
                     else if (raw[j] == '}') { if (--depth == 0) { j++; break; } }
                 }
                 std::string inner = raw.substr(i + 3, j - (i + 3));
                 i = j;
                 Lexer innerLex(inner);
                 auto innerToks = innerLex.tokenize();
                 auto innerNode = Parser::parseExprFromTokens(std::move(innerToks));
                 deref = std::make_unique<Node>(); deref->kind = NK::DerefArray;
                 deref->left = std::move(innerNode); deref->line = line;
             } else {                                  /* #$ref */
                 size_t j = i + 2;
                 if (j < raw.size() && raw[j] == '$') j++;
                 std::string nm;
                 while (j < raw.size() && (isalnum((unsigned char)raw[j]) || raw[j] == '_'))
                     nm += raw[j++];
                 i = j;
                 deref = std::make_unique<Node>(); deref->kind = NK::DerefArray;
                 deref->left = makeScalar(nm, line); deref->line = line;
             }
             auto scNode = std::make_unique<Node>();
             scNode->kind = NK::ScalarFunc; scNode->line = line;
             scNode->left = std::move(deref);
             parts.push_back(makeBin("-", std::move(scNode), makeInt(1, line), line));
             continue;
         }
        /* $1-$9 — capture vars */
        if (raw[i] == '$' && i + 1 < raw.size() && raw[i+1] >= '1' && raw[i+1] <= '9') {
            flush();
            long long n = raw[i+1] - '0'; i += 2;
            auto cv = std::make_unique<Node>(); cv->kind = NK::CaptureVar;
            cv->ival = n; cv->line = line;
            parts.push_back(std::move(cv));
            continue;
        }
        /* ${varname} or ${\expr} */
        if (raw[i] == '$' && i + 1 < raw.size() && raw[i+1] == '{') {
            flush(); i += 2;
            /* ${\expr} — scalar expression: deref(ref(expr)) = expr stringified */
            if (i < raw.size() && raw[i] == '\\') {
                i++;  /* skip \ */
                std::string inner;
                int depth = 1;
                while (i < raw.size() && depth > 0) {
                    char c = raw[i];
                    if (c == '{') depth++;
                    else if (c == '}') { if (--depth == 0) { i++; break; } }
                    inner += c; i++;
                }
                Lexer innerLex(inner);
                auto innerToks = innerLex.tokenize();
                parts.push_back(Parser::parseExprFromTokens(std::move(innerToks)));
            } else {
                /* D333: ${...} content is a simple variable name OR a full
                   expression. perl: "${name}" is just $name (braces are
                   disambiguation, NO deref), but "${EXPR}" where EXPR is not
                   a bare name ("${$r}", "${$_[0]}", "${ $r }") evaluates EXPR
                   and derefs the result as a SCALAR ref ("${$r}" == "$$r").
                   The old code took everything up to the first '}' as a
                   variable NAME, so "${$_[0]}" became a scalar literally
                   named "$_[0]" (undef) — this is what made
                   Mojo::File::to_string ("${$_[0]}") return "" and break
                   Prefork's pid_file. Extract with brace-depth matching (so a
                   nested "${ $h{k} }" survives), trim, then a clean identifier
                   (optionally ::-qualified) is the variable; anything else is
                   an expression to deref. */
                std::string inner;
                int depth = 1;
                while (i < raw.size() && depth > 0) {
                    char c = raw[i];
                    if (c == '{') depth++;
                    else if (c == '}') { if (--depth == 0) { i++; break; } }
                    inner += c; i++;
                }
                size_t bb = 0, ee = inner.size();
                while (bb < ee && isspace((unsigned char)inner[bb])) bb++;
                while (ee > bb && isspace((unsigned char)inner[ee-1])) ee--;
                std::string t = inner.substr(bb, ee - bb);
                /* D343: ${^NAME} control scalars — the same "^NAME" scalar
                   the lexer fuses for the code form (${^PREMATCH}, ${^MATCH},
                   ${^POSTMATCH}, ${^ENCODING}, ${^GLOBAL_PERIOD}). Without
                   this the inner "^NAME" falls to the expression-deref
                   branch below, where a leading "^" does not lex (hard parse
                   error on any string-interpolated caret var). */
                if (t.size() > 1 && t[0] == '^') {
                    bool caretForm = true;
                    for (size_t q = 1; q < t.size(); q++)
                        if (!(isalnum((unsigned char)t[q]) || t[q] == '_' || t[q] == '.')) {
                            caretForm = false; break;
                        }
                    if (caretForm) {
                        parts.push_back(makeScalar(t, line));
                        continue;
                    }
                }
                auto isIdStart = [](char c){ return isalpha((unsigned char)c) || c == '_'; };
                auto isIdChar  = [](char c){ return isalnum((unsigned char)c) || c == '_'; };
                /* ${name{key}} / ${name[idx]}: an identifier (optionally
                   ::-qualified) immediately followed by { or [ — a subscripted
                   hash/array element, not a bare name and not an expression to
                   deref. */
                auto subscriptedElem = [&](const std::string &s) {
                    size_t p = 0, n = s.size();
                    if (p + 1 < n && s[p] == ':' && s[p+1] == ':') p += 2;
                    if (p >= n || !isIdStart(s[p])) return false;
                    while (p < n && isIdChar(s[p])) p++;
                    while (p + 1 < n && s[p] == ':' && s[p+1] == ':') {
                        p += 2;
                        if (p >= n || !isIdStart(s[p])) return false;
                        while (p < n && isIdChar(s[p])) p++;
                    }
                    return p < n && (s[p] == '{' || s[p] == '[');
                };
                bool simple = true;
                {
                    size_t p = 0, n = t.size();
                    if (p < n && t[p] == ':') {                 /* leading :: */
                        if (p + 1 >= n || t[p+1] != ':') simple = false;
                        else p += 2;
                    }
                    if (simple) {
                        if (p >= n || !isIdStart(t[p])) simple = false;
                        else {
                            while (p < n && isIdChar(t[p])) p++;
                            while (p + 1 < n && t[p] == ':' && t[p+1] == ':') {
                                p += 2;
                                if (p >= n || !isIdStart(t[p])) { simple = false; break; }
                                while (p < n && isIdChar(t[p])) p++;
                            }
                            if (simple && p != n) simple = false;
                        }
                    }
                }
                if (simple) {
                    /* ${name} ends the scalar. A following [idx] or {key} is
                       literal text ("${termpat}[:|]"), unlike $name[idx] and
                       ${name[idx]}. */
                    parts.push_back(makeScalar(t, line));
                } else if (subscriptedElem(t)) {
                    /* ${name{key}} / ${name[idx]} — a subscripted hash/array
                       element: perl interpolates $name{key} / $name[idx] (the
                       element's value), NOT a deref. The content is not a bare
                       identifier so it misses the `simple` arm; re-parse "$"+t
                       so the token parser builds the same HashElem / ArrayElem
                       it builds for the equivalent code spelling. Without this
                       the content fell to the ${EXPR} arm, which evaluated
                       "name{key}" as the call name({key}) — "Undefined
                       subroutine &main::name" + "odd number of elements in
                       anonymous hash". (linux-version's
                       eval("$sign ${op_map{$op}} 0").) */
                    std::string withSigil = "$" + t;
                    Lexer elemLex(withSigil);
                    auto elemToks = elemLex.tokenize();
                    parts.push_back(Parser::parseExprFromTokens(std::move(elemToks)));
                } else {
                    /* ${EXPR} — evaluate EXPR, deref the SCALAR ref it yields
                       (same NK::DerefScalar shape the $$word path builds). */
                    Lexer innerLex(t);
                    auto innerToks = innerLex.tokenize();
                    NodePtr exprNode = Parser::parseExprFromTokens(std::move(innerToks));
                    auto d = std::make_unique<Node>();
                    d->kind = NK::DerefScalar;
                    d->left = std::move(exprNode);
                    d->line = line;
                    parts.push_back(std::move(d));
                }
            }
            continue;
        }
        /* D110: "$::name" (and "${::name}" handled above) — the trigger
           requires a letter/underscore right after '$'; a leading '::'
           (main-package shorthand) never matched anything and stayed
           literal text. Route it through the same $varname machinery as
           a written-out "main::name". */
         if (raw[i] == '$' && i + 2 < raw.size() && raw[i+1] == ':' &&
             raw[i+2] == ':' && i + 3 < raw.size() &&
             (isalpha((unsigned char)raw[i+3]) || raw[i+3] == '_')) {
             /* D110: peek past the qualified name — "$::h{k}" / "$::arr[0]" /
                "$::ref->[i]" are element accesses on the qualified container
                (the general $varname machinery below handles subscripts), so
                only hijack when no subscript follows. */
             {
                 size_t j = i + 3;
                 while (j < raw.size() && (isalnum((unsigned char)raw[j]) || raw[j] == '_')) j++;
                 while (j + 1 < raw.size() && raw[j] == ':' && raw[j+1] == ':' &&
                        j + 2 < raw.size() && (isalpha((unsigned char)raw[j+2]) || raw[j+2] == '_')) {
                     j += 2;
                     while (j < raw.size() && (isalnum((unsigned char)raw[j]) || raw[j] == '_')) j++;
                 }
                 if (j >= raw.size() || (raw[j] != '[' && raw[j] != '{' &&
                     !(raw[j] == '-' && j + 1 < raw.size() && raw[j+1] == '>' &&
                       j + 2 < raw.size() && (raw[j+2] == '[' || raw[j+2] == '{')))) {
                     flush(); i += 3; /* skip $ and :: */
                     std::string vname = "main::";
                     while (i < raw.size() && (isalnum((unsigned char)raw[i]) || raw[i] == '_')) vname += raw[i++];
                     while (i + 1 < raw.size() && raw[i] == ':' && raw[i+1] == ':' &&
                            i + 2 < raw.size() && (isalpha((unsigned char)raw[i+2]) || raw[i+2] == '_')) {
                         vname += raw[i++]; vname += raw[i++];
                         while (i < raw.size() && (isalnum((unsigned char)raw[i]) || raw[i] == '_')) vname += raw[i++];
                     }
                     parts.push_back(makeScalar(vname, line));
                     continue;
                 }
                 /* subscript follows: let the bare $varname rule below handle
                    it — it consumes $ + [letter/underscore] + ::-chain +
                    subscripts. Set vnameEmptySignal so its trigger accepts a
                    leading '::': fall through with i unchanged, and pre-seed
                    via the '$' + '::' path by rewriting vname below. */
                 /* The rule below requires a letter right after '$'. Emit the
                    qualified var ourselves through its subscript loop by
                    inlining: consume $ + :: + name + subscripts. */
                  flush(); i += 3; /* skip $ and :: */
                 std::string vname2 = "main::";
                 while (i < raw.size() && (isalnum((unsigned char)raw[i]) || raw[i] == '_')) vname2 += raw[i++];
                 while (i + 1 < raw.size() && raw[i] == ':' && raw[i+1] == ':' &&
                        i + 2 < raw.size() && (isalpha((unsigned char)raw[i+2]) || raw[i+2] == '_')) {
                     vname2 += raw[i++]; vname2 += raw[i++];
                     while (i < raw.size() && (isalnum((unsigned char)raw[i]) || raw[i] == '_')) vname2 += raw[i++];
                 }
                 NodePtr qnode = makeScalar(vname2, line);
                 bool haveSubscriptQ = false;
                 for (;;) {
                     bool arrowSeenQ = false;
                     if (i + 1 < raw.size() && raw[i] == '-' && raw[i+1] == '>' &&
                         i + 2 < raw.size() && (raw[i+2] == '[' || raw[i+2] == '{')) {
                         i += 2; arrowSeenQ = true;
                     }
                     if (i < raw.size() && raw[i] == '[') {
                         size_t saveBr = i;
                         i++;
                         std::string idx_s;
                         while (i < raw.size() && raw[i] != ']') idx_s += raw[i++];
                         bool closed = (i < raw.size());
                         if (closed) i++;
                         /* A bracket whose index is neither a number nor a
                            sigil/`-` expression isn't a subscript — it's a
                            literal regex/glob `[...]` bracket. Emit it as
                         text so interpolation of patterns doesn't crash.
                         A sigil/`-`-prefixed index ($i, @a, -1) IS a real subscript,
                         not a literal bracket. */
                         if (!idx_s.empty() &&
                             !looksNumericSubscript(idx_s) &&
                             !(idx_s[0] == '$' || idx_s[0] == '@' || idx_s[0] == '-')) {
                             cur_s += raw[saveBr];
                             cur_s += idx_s;
                             if (closed) cur_s += ']';
                             continue;
                         }
                         NodePtr idxExpr;
                         if (!idx_s.empty() && (idx_s[0] == '$' || idx_s[0] == '@' || idx_s[0] == '-')) {
                             Lexer il(idx_s); auto itoks = il.tokenize();
                             idxExpr = Parser::parseExprFromTokens(std::move(itoks));
                         } else {
                             long long idx = idx_s.empty() ? 0 : std::stoll(idx_s);
                             idxExpr = makeInt(idx, line);
                         }
                         if (!arrowSeenQ && !haveSubscriptQ) {
                             auto n = std::make_unique<Node>(); n->kind = NK::ArrayElem;
                             n->name = vname2; n->left = std::move(idxExpr); n->line = line;
                             qnode = std::move(n);
                         } else {
                             auto n = std::make_unique<Node>(); n->kind = NK::ArrowDeref;
                             n->sval = "array"; n->left = std::move(qnode);
                             n->right = std::move(idxExpr); n->line = line;
                             qnode = std::move(n);
                         }
                         haveSubscriptQ = true;
                         continue;
                     }
                     if (i < raw.size() && raw[i] == '{') {
                         i++;
                         std::string key_s;
                         while (i < raw.size() && raw[i] != '}') key_s += raw[i++];
                         if (i < raw.size()) i++;
                         NodePtr keyExpr;
                         if (!key_s.empty() && (key_s[0] == '$' || key_s[0] == '@')) {
                             Lexer kl(key_s); auto ktoks = kl.tokenize();
                             keyExpr = Parser::parseExprFromTokens(std::move(ktoks));
                         } else {
                             keyExpr = litStr(stripInterpKeyQuotes(key_s), line);
                         }
                         if (!arrowSeenQ && !haveSubscriptQ) {
                             auto n = std::make_unique<Node>(); n->kind = NK::HashElem;
                             n->name = vname2; n->left = std::move(keyExpr); n->line = line;
                             qnode = std::move(n);
                         } else {
                             auto n = std::make_unique<Node>(); n->kind = NK::ArrowDeref;
                             n->sval = "hash"; n->left = std::move(qnode);
                             n->right = std::move(keyExpr); n->line = line;
                             qnode = std::move(n);
                         }
                         haveSubscriptQ = true;
                         continue;
                     }
                     break;
                 }
                 parts.push_back(std::move(qnode));
                 continue;
             }
         }
        /* $varname possibly followed by [idx]/{key}, and/or a D72 arrow-deref
           chain: ->[idx], ->{key}, and further adjacent [idx]/{key} segments
           (real Perl treats $ref->{a}{b} and $ref->{a}->{b} identically —
           only the *first* subscript needs an explicit "->"). Without an
           explicit "->" before the first subscript, it means plain
           @varname/%varname element access ($arr[i]/$hash{k}), matching
           pre-existing behavior; an explicit "->" (or any subscript after
           the first one in a chain) means dereferencing $varname instead. */
        if (raw[i] == '$' && i + 1 < raw.size() && (isalpha(raw[i+1]) || raw[i+1] == '_')) {
            flush(); i++;
            std::string vname;
            while (i < raw.size() && (isalnum(raw[i]) || raw[i] == '_')) vname += raw[i++];
            /* $Pkg::var — consume ::Name chains. D110: also handle the
               $::name form (leading '::' = main) — previously the trigger
               required a letter/underscore right after '$', so "$::x"
               stayed literal text. */
            if (vname.empty() && i + 1 < raw.size() && raw[i] == ':' &&
                raw[i+1] == ':' && i + 2 < raw.size() &&
                (isalpha(raw[i+2]) || raw[i+2] == '_')) {
                vname = "main::";
                i += 2;
            }
            while (i + 1 < raw.size() && raw[i] == ':' && raw[i+1] == ':' &&
                   i + 2 < raw.size() && (isalpha(raw[i+2]) || raw[i+2] == '_')) {
                vname += raw[i++]; vname += raw[i++]; /* :: */
                while (i < raw.size() && (isalnum(raw[i]) || raw[i] == '_')) vname += raw[i++];
            }

            /* D110: "$Pkg::arr[0]"/"$Pkg::h{k}" — a qualified name followed
               by a subscript is element access on the qualified array/hash,
               NOT element access on a bare-named container (the old code
               dropped the package prefix). */
            if (!vname.empty() && vname.find("::") != std::string::npos) {
                NodePtr qnode = makeScalar(vname, line);
                bool haveSubscriptQ = false;
                for (;;) {
                    bool arrowSeenQ = false;
                    size_t saveQ = i;
                    if (i + 1 < raw.size() && raw[i] == '-' && raw[i+1] == '>' &&
                        i + 2 < raw.size() && (raw[i+2] == '[' || raw[i+2] == '{')) {
                        i += 2;
                        arrowSeenQ = true;
                    }
                    if (i < raw.size() && raw[i] == '[') {
                        i++;
                        std::string idx_s;
                        while (i < raw.size() && raw[i] != ']') idx_s += raw[i++];
                        if (i < raw.size()) i++;
                        NodePtr idxExpr;
                        if (!idx_s.empty() && (idx_s[0] == '$' || idx_s[0] == '@' || idx_s[0] == '-')) {
                            Lexer il(idx_s); auto itoks = il.tokenize();
                            idxExpr = Parser::parseExprFromTokens(std::move(itoks));
                        } else {
                            long long idx = idx_s.empty() ? 0 : std::stoll(idx_s);
                            idxExpr = makeInt(idx, line);
                        }
                        if (!arrowSeenQ && !haveSubscriptQ) {
                            auto n = std::make_unique<Node>(); n->kind = NK::ArrayElem;
                            n->name = vname; n->left = std::move(idxExpr); n->line = line;
                            qnode = std::move(n);
                        } else {
                            auto n = std::make_unique<Node>(); n->kind = NK::ArrowDeref;
                            n->sval = "array"; n->left = std::move(qnode);
                            n->right = std::move(idxExpr); n->line = line;
                            qnode = std::move(n);
                        }
                        haveSubscriptQ = true;
                        continue;
                    }
                    if (i < raw.size() && raw[i] == '{') {
                        i++;
                        std::string key_s;
                        while (i < raw.size() && raw[i] != '}') key_s += raw[i++];
                        if (i < raw.size()) i++;
                        NodePtr keyExpr;
                        if (!key_s.empty() && (key_s[0] == '$' || key_s[0] == '@')) {
                            Lexer kl(key_s); auto ktoks = kl.tokenize();
                            keyExpr = Parser::parseExprFromTokens(std::move(ktoks));
                        } else {
                            keyExpr = litStr(stripInterpKeyQuotes(key_s), line);
                        }
                        if (!arrowSeenQ && !haveSubscriptQ) {
                            auto n = std::make_unique<Node>(); n->kind = NK::HashElem;
                            n->name = vname; n->left = std::move(keyExpr); n->line = line;
                            qnode = std::move(n);
                        } else {
                            auto n = std::make_unique<Node>(); n->kind = NK::ArrowDeref;
                            n->sval = "hash"; n->left = std::move(qnode);
                            n->right = std::move(keyExpr); n->line = line;
                            qnode = std::move(n);
                        }
                        haveSubscriptQ = true;
                        continue;
                    }
                    if (arrowSeenQ) i = saveQ;
                    break;
                }
                parts.push_back(std::move(qnode));
                continue;
            }
            NodePtr node = makeScalar(vname, line);
            bool haveSubscript = false;
            for (;;) {
                bool arrowSeen = false;
                size_t save = i;
                if (i + 1 < raw.size() && raw[i] == '-' && raw[i+1] == '>') {
                    /* Only consume "->" here if it's actually followed by a
                       subscript — real Perl's interpolation doesn't support
                       ->method(...)/->(...) calls, so "$obj->method" must
                       leave "->method" as literal text for the outer scan. */
                    if (i + 2 < raw.size() && (raw[i+2] == '[' || raw[i+2] == '{')) {
                        i += 2;
                        arrowSeen = true;
                    }
                }
                if (i < raw.size() && raw[i] == '[') {
                    size_t saveBr = i;
                    i++;
                    std::string idx_s;
                    while (i < raw.size() && raw[i] != ']') idx_s += raw[i++];
                    bool closed = (i < raw.size());
                    if (closed) i++;
                    /* A bracket whose index is neither a number nor a
                       sigil/`-` expression isn't a subscript — it's a
                       literal regex/glob `[...]` bracket. Emit it as text
                    text so interpolation of patterns doesn't crash.
                    A sigil/`-`-prefixed index ($i, @a, -1) IS a real subscript,
                    not a literal bracket. */
                    if (!idx_s.empty() &&
                        !looksNumericSubscript(idx_s) &&
                        !(idx_s[0] == '$' || idx_s[0] == '@' || idx_s[0] == '-')) {
                        cur_s += raw[saveBr];
                        cur_s += idx_s;
                        if (closed) cur_s += ']';
                        continue;
                    }
                    NodePtr idxExpr;
                    if (!idx_s.empty() && (idx_s[0] == '$' || idx_s[0] == '@' || idx_s[0] == '-')) {
                        Lexer il(idx_s); auto itoks = il.tokenize();
                        idxExpr = Parser::parseExprFromTokens(std::move(itoks));
                    } else {
                        long long idx = idx_s.empty() ? 0 : std::stoll(idx_s);
                        idxExpr = makeInt(idx, line);
                    }
                    if (!arrowSeen && !haveSubscript) {
                        /* first subscript, no "->": plain $arr[idx] */
                        auto n = std::make_unique<Node>(); n->kind = NK::ArrayElem;
                        n->name = vname; n->left = std::move(idxExpr); n->line = line;
                        node = std::move(n);
                    } else {
                        auto n = std::make_unique<Node>(); n->kind = NK::ArrowDeref;
                        n->sval = "array"; n->left = std::move(node);
                        n->right = std::move(idxExpr); n->line = line;
                        node = std::move(n);
                    }
                    haveSubscript = true;
                    continue;
                }
                if (i < raw.size() && raw[i] == '{') {
                    i++;
                    while (i < raw.size() && isspace((unsigned char)raw[i])) i++;
                    std::string key_s;
                    while (i < raw.size() && raw[i] != '}') key_s += raw[i++];
                    if (i < raw.size()) i++;
                    NodePtr keyExpr;
                    if (!key_s.empty() && (key_s[0] == '$' || key_s[0] == '@')) {
                        Lexer kl(key_s); auto ktoks = kl.tokenize();
                        keyExpr = Parser::parseExprFromTokens(std::move(ktoks));
                    } else {
                        keyExpr = litStr(stripInterpKeyQuotes(key_s), line);
                    }
                    if (!arrowSeen && !haveSubscript) {
                        /* first subscript, no "->": plain $hash{key} */
                        auto n = std::make_unique<Node>(); n->kind = NK::HashElem;
                        n->name = vname; n->left = std::move(keyExpr); n->line = line;
                        node = std::move(n);
                    } else {
                        auto n = std::make_unique<Node>(); n->kind = NK::ArrowDeref;
                        n->sval = "hash"; n->left = std::move(node);
                        n->right = std::move(keyExpr); n->line = line;
                        node = std::move(n);
                    }
                    haveSubscript = true;
                    continue;
                }
                if (arrowSeen) i = save;  /* rewind an unconsumed "->" */
                break;
            }
            parts.push_back(std::move(node));
            continue;
        }
        /* @{expr} — deref expr as array, join elements with space */
        if (raw[i] == '@' && i + 1 < raw.size() && raw[i+1] == '{') {
            flush(); i += 2;
            std::string inner;
            int depth = 1;
            while (i < raw.size() && depth > 0) {
                char c = raw[i];
                if (c == '{') depth++;
                else if (c == '}') { if (--depth == 0) { i++; break; } }
                inner += c; i++;
            }
            Lexer innerLex(inner);
            auto innerToks = innerLex.tokenize();
            NodePtr exprNode = Parser::parseExprFromTokens(std::move(innerToks));
            /* D120: @{expr}[indices] / @{expr}{keys} — a slice directly on
               the derefed ref, not a join of the whole thing plus literal
               bracket text. Same node shapes the token-level parser emits
               (ArraySlice/HashSlice with the ref expr in `left`). */
            if (i < raw.size() && (raw[i] == '[' || raw[i] == '{')) {
                bool isArr = raw[i] == '[';

                parts.push_back(parseSubscriptGroup(raw, i, line, nullptr, isArr,
                                                    std::move(exprNode)));
                continue;
            }
            auto derefNode = std::make_unique<Node>();
            derefNode->kind = NK::DerefArray; derefNode->left = std::move(exprNode); derefNode->line = line;
            auto joinNode = std::make_unique<Node>();
            joinNode->kind = NK::JoinFunc; joinNode->left = makeScalar("\"", line);   /* D365: $" */
            joinNode->args.push_back(std::move(derefNode)); joinNode->line = line;
            parts.push_back(std::move(joinNode));
            continue;
        }
        /* @$ref — deref scalar ref as array, join with $" (D365) */
        if (raw[i] == '@' && i + 1 < raw.size() && raw[i+1] == '$') {
            flush(); i += 2;
            std::string vname;
            while (i < raw.size() && (isalnum(raw[i]) || raw[i] == '_')) vname += raw[i++];
            auto derefNode = std::make_unique<Node>();
            derefNode->kind = NK::DerefArray; derefNode->left = makeScalar(vname, line); derefNode->line = line;
            /* D120: @$ref[indices] / @$ref{keys} — slice on the derefed
               ref. Same node shapes the token-level parser emits. */
            if (i < raw.size() && (raw[i] == '[' || raw[i] == '{')) {
                bool isArr = raw[i] == '[';
                parts.push_back(parseSubscriptGroup(raw, i, line, nullptr, isArr,
                                                    std::move(derefNode)));
                continue;
            }
            auto joinNode = std::make_unique<Node>();
            joinNode->kind = NK::JoinFunc; joinNode->left = makeScalar("\"", line);   /* D365: $" */
            joinNode->args.push_back(std::move(derefNode)); joinNode->line = line;
            parts.push_back(std::move(joinNode));
            continue;
        }
        /* D110: "%::h{k}" — same leading-'::' gap as the @ form below
           (a % trigger exists for bare names only). */
        if (raw[i] == '%' && i + 2 < raw.size() && raw[i+1] == ':' &&
            raw[i+2] == ':' && i + 3 < raw.size() &&
            (isalpha((unsigned char)raw[i+3]) || raw[i+3] == '_')) {
            flush(); i += 3; /* skip % and :: */
            std::string vname = "main::";
            while (i < raw.size() && (isalnum((unsigned char)raw[i]) || raw[i] == '_')) vname += raw[i++];
            while (i + 1 < raw.size() && raw[i] == ':' && raw[i+1] == ':' &&
                   i + 2 < raw.size() && (isalpha((unsigned char)raw[i+2]) || raw[i+2] == '_')) {
                vname += raw[i++]; vname += raw[i++];
                while (i < raw.size() && (isalnum((unsigned char)raw[i]) || raw[i] == '_')) vname += raw[i++];
            }
            NodePtr listNodeH = nullptr;
            if (i < raw.size() && raw[i] == '{') {
                i++;
                std::string inner;
                int depth = 1;
                while (i < raw.size() && depth > 0) {
                    char c = raw[i];
                    if (c == '{') depth++;
                    else if (c == '}') { if (--depth == 0) { i++; break; } }
                    inner += c; i++;
                }
                Lexer kl(inner);
                auto ktoks = kl.tokenize();
                NodeList keys = Parser::parseExprListFromTokens(std::move(ktoks));
                auto n = std::make_unique<Node>();
                n->kind = NK::HashSlice; n->name = vname;
                n->args = std::move(keys); n->line = line;
                listNodeH = std::move(n);
            } else {
                auto n = std::make_unique<Node>(); n->kind = NK::HashVar;
                n->name = vname; n->line = line;
                listNodeH = std::move(n);
            }
            auto sepNodeH  = makeStr(" ", line);
            auto joinNodeH = std::make_unique<Node>(); joinNodeH->kind = NK::JoinFunc;
            joinNodeH->left = std::move(sepNodeH);
            joinNodeH->args.push_back(std::move(listNodeH));
            joinNodeH->line = line;
            parts.push_back(std::move(joinNodeH));
            continue;
        }
        /* D110: "@::arr" (and "%::h{k}") — the trigger requires a
           letter/underscore right after '@'; a leading '::' (main-package
           shorthand) never matched anything and stayed literal text.
           Route it through the same @arr machinery as a written-out
           "main::arr". Don't hijack "@::arr[0]" — a following '[' must
           fall through to the bare @arr rule below (which handles
           slices). */
        if (raw[i] == '@' && i + 2 < raw.size() && raw[i+1] == ':' &&
            raw[i+2] == ':' && i + 3 < raw.size() &&
            (isalpha((unsigned char)raw[i+3]) || raw[i+3] == '_') &&
            raw[i+3] != '[' && raw[i+3] != '{') {
            flush(); i += 3; /* skip @ and :: */
            std::string vname = "main::";
            while (i < raw.size() && (isalnum((unsigned char)raw[i]) || raw[i] == '_')) vname += raw[i++];
            while (i + 1 < raw.size() && raw[i] == ':' && raw[i+1] == ':' &&
                   i + 2 < raw.size() && (isalpha((unsigned char)raw[i+2]) || raw[i+2] == '_')) {
                vname += raw[i++]; vname += raw[i++];
                while (i < raw.size() && (isalnum((unsigned char)raw[i]) || raw[i] == '_')) vname += raw[i++];
            }
            NodePtr listNode;
            if (i < raw.size() && raw[i] == '[') {
                i++;
                std::string inner;
                int depth = 1;
                while (i < raw.size() && depth > 0) {
                    char c = raw[i];
                    if (c == '[') depth++;
                    else if (c == ']') { if (--depth == 0) { i++; break; } }
                    inner += c; i++;
                }
                Lexer il(inner);
                auto itoks = il.tokenize();
                NodeList indices = Parser::parseExprListFromTokens(std::move(itoks));
                auto n = std::make_unique<Node>();
                n->kind = NK::ArraySlice; n->name = vname;
                n->args = std::move(indices); n->line = line;
                listNode = std::move(n);
            } else {
                auto n = std::make_unique<Node>(); n->kind = NK::ArrayVar;
                n->name = vname; n->line = line;
                listNode = std::move(n);
            }
            auto sepNode2  = makeScalar("\"", line);   /* D365: $" */
            auto joinNode2 = std::make_unique<Node>(); joinNode2->kind = NK::JoinFunc;
            joinNode2->left = std::move(sepNode2);
            joinNode2->args.push_back(std::move(listNode));
            joinNode2->line = line;
            parts.push_back(std::move(joinNode2));
            continue;
        }
        /* @arr — interpolate entire array joined by $" (default space); or,
            D73, @arr[LIST]/@hash{LIST} — an array/hash SLICE, also joined
            by $" the same way. Previously only the whole-array form was
            recognized: "@arr[1,2]" interpolated the *entire* array (all of
            it, space-joined) and then appended the literal, un-parsed text
            "[1,2]" afterward, since nothing here ever looked for a
            following [ or {; "@h{'a','b'}" was worse — @h isn't even a
            valid array/hash name by itself, so it silently interpolated as
            an empty array ("") followed by literal "{'a','b'}" text. */
        if (raw[i] == '@' && i + 1 < raw.size() && (isalpha(raw[i+1]) || raw[i+1] == '_')) {
            flush(); i++;
            std::string vname;
            while (i < raw.size() && (isalnum(raw[i]) || raw[i] == '_')) vname += raw[i++];
            /* @Pkg::arr — consume ::Name chains. D110: also the @::arr
               (main::) form, mirroring the $ trigger above. */
            if (vname.empty() && i + 1 < raw.size() && raw[i] == ':' &&
                raw[i+1] == ':' && i + 2 < raw.size() &&
                (isalpha(raw[i+2]) || raw[i+2] == '_')) {
                vname = "main::";
                i += 2;
            }
            while (i + 1 < raw.size() && raw[i] == ':' && raw[i+1] == ':' &&
                   i + 2 < raw.size() && (isalpha(raw[i+2]) || raw[i+2] == '_')) {
                vname += raw[i++]; vname += raw[i++];
                while (i < raw.size() && (isalnum(raw[i]) || raw[i] == '_')) vname += raw[i++];
            }

            NodePtr listNode;
            if (i < raw.size() && (raw[i] == '[' || raw[i] == '{')) {
                char open = raw[i], close = (open == '[') ? ']' : '}';
                i++;
                std::string inner;
                int depth = 1;
                while (i < raw.size() && depth > 0) {
                    char c = raw[i];
                    if (c == open) depth++;
                    else if (c == close) { if (--depth == 0) { i++; break; } }
                    inner += c; i++;
                }
                Lexer il(inner);
                auto itoks = il.tokenize();
                NodeList indices = Parser::parseExprListFromTokens(std::move(itoks));
                auto n = std::make_unique<Node>();
                n->kind = (open == '[') ? NK::ArraySlice : NK::HashSlice;
                n->name = vname; n->args = std::move(indices); n->line = line;
                listNode = std::move(n);
            } else {
                auto n = std::make_unique<Node>(); n->kind = NK::ArrayVar;
                n->name = vname; n->line = line;
                listNode = std::move(n);
            }
            /* join the (whole-array or slice) list with $" (D365) */
            auto sepNode  = makeScalar("\"", line);
            auto joinNode = std::make_unique<Node>(); joinNode->kind = NK::JoinFunc;
            joinNode->left = std::move(sepNode);
            joinNode->args.push_back(std::move(listNode));
            joinNode->line = line;
            parts.push_back(std::move(joinNode));
            continue;
        }
        cur_s += raw[i++];
    }
    flush();

    if (parts.empty()) return makeStr("", line);
    if (parts.size() == 1) {
        /* D299d: "$x" is a string: a reference stringifies, undef is ""
           (perl's stringify op; ival 1 names it "string" in warnings) */
        if (parts[0]->kind == NK::StringLit) return std::move(parts[0]);
        auto b = makeBin(".", makeStr("", line), std::move(parts[0]), line);
        b->ival = 1;
        return b;
    }

    /* fold into left-associative concat chain */
    auto result = std::move(parts[0]);
    for (size_t j = 1; j < parts.size(); j++)
        result = makeBin(".", std::move(result), std::move(parts[j]), line);
    result->ival = 2;   /* D299f: an interpolated string ("Useless use of string") */
    return result;
}

NodeList Parser::parseArgList() {
    NodeList args;
    consume(TK::LPAREN, "(");
    while (!check(TK::RPAREN) && !check(TK::EOF_TOK)) {
        args.push_back(parseExpr());
        if (!match(TK::COMMA)) break;
    }
    consume(TK::RPAREN, ")");
    return args;
}

/* ── format / write ─────────────────────────────────────────────────────── */

/* Parse a picture line from the token stream.  Returns a node where:
 *   sval = picture line text (reconstructed from tokens)
 *   ival = number of format fields found
 *   args = empty (field info stored in sval)
 *
 * Reads tokens until the line number changes or we hit a terminator. */
/* D299h: `format NAME =` (the lexer hands over the raw body). It becomes
   the sub PERLC_FORMAT::NAME, one formline(PICTURE, ARGS) call per picture
   line; a picture line with fields is followed by its argument line (or a
   `{ ... }` block of them). `#` in column 1 is a comment. */
NodePtr Parser::parseFormat() {
    int line = cur().line;
    consume(TK::KW_FORMAT);
    std::string name = "STDOUT";
    if (check(TK::IDENT)) { name = cur().text; advance(); }
    consume(TK::ASSIGN, "=");
    std::string body;
    int bodyLine = line + 1;
    if (check(TK::FORMAT_BODY)) { body = cur().text; bodyLine = cur().line; advance(); }
    /* the `;` after the body is the statement's own (parseModifier takes it) */

    std::vector<std::string> lines;
    {
        size_t p = 0;
        while (p < body.size()) {
            size_t e = body.find('\n', p);
            lines.push_back(body.substr(p, e - p));
            p = e == std::string::npos ? body.size() : e + 1;
        }
    }
    NodeList stmts;
    auto hasField = [](const std::string &l) {
        return l.find('@') != std::string::npos || l.find('^') != std::string::npos;
    };
    for (size_t i = 0; i < lines.size(); i++) {
        const std::string &pic = lines[i];
        int ln = bodyLine + (int)i;
        if (!pic.empty() && pic[0] == '#') continue;
        auto call = std::make_unique<Node>();
        call->kind = NK::Call; call->name = "formline"; call->line = ln;
        call->args.push_back(makeStr(pic + "\n", ln));
        if (hasField(pic) && i + 1 < lines.size()) {
            /* the argument line; a leading `{` runs to its matching `}` */
            std::string argText = lines[++i];
            call->line = ln + 1;   /* warnings name the argument line */
            size_t k = argText.find_first_not_of(" \t");
            if (k != std::string::npos && argText[k] == '{') {
                int depth = 0;
                auto count = [&](const std::string &t) {
                    for (char c : t) { if (c == '{') depth++; else if (c == '}') depth--; }
                };
                count(argText);
                while (depth > 0 && i + 1 < lines.size()) { argText += "\n" + lines[++i]; count(lines[i]); }
                size_t a = argText.find('{'), b = argText.rfind('}');
                argText = argText.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
            }
            Lexer lx(argText);
            auto toks = lx.tokenize();
            for (auto &t : toks) t.line += ln;   /* the argument line's own number */
            Parser sub(std::move(toks));
            sub.currentPackage_ = currentPackage_;
            sub.importMap_ = importMap_;
            while (!sub.check(TK::EOF_TOK)) {
                if (sub.match(TK::COMMA)) continue;
                call->args.push_back(sub.parseAssign());
                if (!sub.match(TK::COMMA)) break;
            }
        }
        auto es = std::make_unique<Node>();
        es->kind = NK::ExprStmt; es->left = std::move(call); es->line = ln;
        stmts.push_back(std::move(es));
    }
    auto n = std::make_unique<Node>();
    n->kind = NK::SubDef;
    /* in the declaring package, so its variables resolve there */
    static const std::set<std::string> mainOnly = {"STDOUT", "STDERR", "STDIN", "ARGV",
                                                  "STDOUT_TOP", "STDERR_TOP"};
    n->name = (name.find("::") != std::string::npos ? name.substr(0, name.rfind("::"))
               : (currentPackage_.empty() || mainOnly.count(name)) ? "main" : currentPackage_)
              + "::__PERLC_FORMAT__" + name.substr(name.find("::") != std::string::npos ? name.rfind("::") + 2 : 0);
    n->line = line;
    n->body = makeBlock(std::move(stmts), line);
    return n;
}

NodePtr Parser::parseWrite() {
    int line = cur().line;
    consume(TK::KW_WRITE);

    auto n = std::make_unique<Node>();
    n->kind = NK::WriteStmt;
    n->line = line;
    /* write [FILEHANDLE] / write(FILEHANDLE) / write($fh) */
    bool hp = match(TK::LPAREN);
    if (check(TK::IDENT)) {
        n->name = cur().text; advance();
    } else if (!check(TK::RPAREN) && !check(TK::SEMI) && !check(TK::RBRACE) &&
               !check(TK::EOF_TOK) && !isModifier()) {
        n->left = parsePrimary();
    }
    if (hp) consume(TK::RPAREN, ")");
    return n;
}
