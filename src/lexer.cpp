#include "lexer.h"
#include <stdexcept>
#include <unordered_map>
#include <deque>
#include <string>

static const std::unordered_map<std::string, TK> KEYWORDS = {
    {"my",       TK::KW_MY},    {"our",      TK::KW_OUR},
    {"local",    TK::KW_LOCAL}, {"if",       TK::KW_IF},
    {"elsif",    TK::KW_ELSIF}, {"else",     TK::KW_ELSE},
    {"unless",   TK::KW_UNLESS},{"while",    TK::KW_WHILE},
    {"until",    TK::KW_UNTIL}, {"for",      TK::KW_FOR},
    {"foreach",  TK::KW_FOREACH},{"do",      TK::KW_DO},
    {"last",     TK::KW_LAST},  {"next",     TK::KW_NEXT},
    {"redo",     TK::KW_REDO},  {"return",   TK::KW_RETURN},
    {"continue", TK::KW_CONTINUE},
    {"goto",     TK::KW_GOTO},
    {"sub",      TK::KW_SUB},   {"use",      TK::KW_USE},   {"require",  TK::KW_REQUIRE},
    {"strict",   TK::KW_STRICT},{"warnings", TK::KW_WARNINGS},
    {"print",    TK::KW_PRINT},  {"say",      TK::KW_SAY},
    {"printf",   TK::KW_PRINTF}, {"sprintf",  TK::KW_SPRINTF},
    {"open",     TK::KW_OPEN},   {"close",    TK::KW_CLOSE},
    {"eof",      TK::KW_EOF},    {"die",      TK::KW_DIE},   {"unlink",   TK::KW_UNLINK},
    {"push",     TK::KW_PUSH},  {"pop",      TK::KW_POP},
    {"shift",    TK::KW_SHIFT}, {"unshift",  TK::KW_UNSHIFT},
    {"scalar",   TK::KW_SCALAR},{"defined",  TK::KW_DEFINED},
    {"undef",    TK::KW_UNDEF},
    {"and",      TK::KW_AND},   {"or",       TK::KW_OR},
    {"not",      TK::KW_NOT},
    {"keys",     TK::KW_KEYS},  {"values",   TK::KW_VALUES},
    {"exists",   TK::KW_EXISTS},{"delete",   TK::KW_DELETE},
    {"each",     TK::KW_EACH},   {"sort",     TK::KW_SORT},
    {"chomp",    TK::KW_CHOMP},  {"chop",     TK::KW_CHOP},
    {"length",   TK::KW_LENGTH}, {"substr",   TK::KW_SUBSTR},
    {"join",     TK::KW_JOIN},   {"split",    TK::KW_SPLIT},
    {"index",    TK::KW_INDEX},  {"rindex",   TK::KW_RINDEX},
    {"uc",       TK::KW_UC},     {"lc",       TK::KW_LC},
    {"ucfirst",  TK::KW_UCFIRST},{"lcfirst",  TK::KW_LCFIRST},
    {"reverse",  TK::KW_REVERSE},{"splice",   TK::KW_SPLICE},
    {"ref",      TK::KW_REF},
    {"abs",      TK::KW_ABS},   {"int",      TK::KW_INT},
    {"sqrt",     TK::KW_SQRT},
    {"chr",      TK::KW_CHR},   {"ord",      TK::KW_ORD},
    {"hex",      TK::KW_HEX},   {"oct",      TK::KW_OCT},
    {"map",      TK::KW_MAP},   {"grep",     TK::KW_GREP},
    {"warn",     TK::KW_WARN},  {"system",   TK::KW_SYSTEM}, {"eval",    TK::KW_EVAL},
    {"bless",    TK::KW_BLESS}, {"package",  TK::KW_PACKAGE},
    {"wantarray",TK::KW_WANTARRAY}, {"caller", TK::KW_CALLER},
    {"state",    TK::KW_STATE},
    {"BEGIN",    TK::KW_BEGIN},     {"END",    TK::KW_END},
    {"chdir",    TK::KW_CHDIR},     {"mkdir",  TK::KW_MKDIR},
    {"rmdir",    TK::KW_RMDIR},     {"rename", TK::KW_RENAME},
    {"chmod",    TK::KW_CHMOD},
    {"opendir",  TK::KW_OPENDIR},   {"readdir",TK::KW_READDIR},
    {"closedir", TK::KW_CLOSEDIR},
    {"rand",     TK::KW_RAND},      {"srand",  TK::KW_SRAND},
    {"time",     TK::KW_TIME},      {"localtime",TK::KW_LOCALTIME}, {"gmtime", TK::KW_GMTIME},
    {"sleep",    TK::KW_SLEEP},     {"alarm",  TK::KW_ALARM},
    {"seek",     TK::KW_SEEK},      {"tell",   TK::KW_TELL},
    {"binmode",  TK::KW_BINMODE},   {"stat",   TK::KW_STAT},
    {"lstat",    TK::KW_LSTAT},     {"glob",   TK::KW_GLOB},
    {"read",     TK::KW_READ},      {"fileno", TK::KW_FILENO},
    {"truncate", TK::KW_TRUNCATE},
    {"pos",            TK::KW_POS},
    {"lock",           TK::KW_LOCK},
    {"cond_wait",      TK::KW_COND_WAIT},
    {"cond_signal",    TK::KW_COND_SIGNAL},
    {"cond_broadcast", TK::KW_COND_BROADCAST},
    {"sum",      TK::KW_SUM},       {"min",    TK::KW_MIN},    {"max",    TK::KW_MAX},
    {"first",    TK::KW_FIRST},     {"any",    TK::KW_ANY},    {"all",    TK::KW_ALL},
    {"none",     TK::KW_NONE},      {"uniq",   TK::KW_UNIQ},   {"reduce", TK::KW_REDUCE},
    {"tie",    TK::KW_TIE},     {"untie",    TK::KW_UNTIE},
    {"pack",   TK::KW_PACK},    {"unpack",   TK::KW_UNPACK},
    {"format", TK::KW_FORMAT},  {"write",    TK::KW_WRITE},
};

/* D128: process-wide registry of source-file names. Token::file points at
   an element's heap storage, and tokens are copied around by value and
   outlive the Lexer that made them, so the pointed-at std::string must
   never move or die. A std::deque guarantees element-address stability
   across push_back (unlike std::vector, which reallocates), and this
   registry only grows (one entry per lexed source file per process —
   the driver lexes the main script plus a handful of inlined modules,
   so size is trivial). The registry is only ever touched from the single-
   threaded compile path (no thread ever shares Token streams), so no
   synchronization is needed. */
static std::deque<std::string> s_token_files;

const char *lexer_register_source_file(const std::string &name) {
    s_token_files.push_back(name);
    return s_token_files.back().c_str();
}

Lexer::Lexer(std::string src, const std::string &sourceName) : src_(std::move(src)) {
    if (!sourceName.empty())
        fileTag_ = lexer_register_source_file(sourceName);
}

char Lexer::peek(int offset) const {
    size_t p = pos_ + offset;
    return p < src_.size() ? src_[p] : '\0';
}

char Lexer::advance() {
    char c = src_[pos_++];
    if (c == '\n') line_++;
    return c;
}

void Lexer::skipLineComment() {
    while (pos_ < src_.size() && src_[pos_] != '\n') pos_++;
}

Token Lexer::readNumber() {
    size_t start = pos_;
    bool   isFloat = false;
    if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
        pos_ += 2;
        while (isxdigit(peek())) pos_++;
        return {TK::INT, src_.substr(start, pos_ - start), line_};
    }
    /* Perl 5.14+ binary literal: 0b10000000 / 0B10000000. Without this the
       generic digit loop below lexes the leading `0` alone and leaves
       `b10000000` as a bareword — Mojo::WebSocket's `0b10000000` FIN-bit
       mask was a hard parse error. Readability underscores are consumed and
       stripped, matching the decimal path. */
    if (peek() == '0' && (peek(1) == 'b' || peek(1) == 'B')) {
        pos_ += 2;
        while (peek() == '0' || peek() == '1' || peek() == '_') pos_++;
        std::string btxt = src_.substr(start, pos_ - start);
        std::string clean; for (char c : btxt) if (c != '_') clean += c;
        return {TK::INT, clean, line_};
    }
    while (isdigit(peek()) || peek() == '_') pos_++;
    if (peek() == '.' && isdigit(peek(1))) {
        isFloat = true; pos_++;
        while (isdigit(peek()) || peek() == '_') pos_++;
    }
    if (peek() == 'e' || peek() == 'E') {
        isFloat = true; pos_++;
        if (peek() == '+' || peek() == '-') pos_++;
        while (isdigit(peek())) pos_++;
    }
    std::string text = src_.substr(start, pos_ - start);
    /* strip underscores from numeric literals */
    std::string clean; for (char c : text) if (c != '_') clean += c;
    return {isFloat ? TK::FLOAT : TK::INT, clean, line_};
}

Token Lexer::readString(char delim, bool interpolates, char openDelim) {
    pos_++; /* skip opening delimiter */
    std::string raw;
    bool wide = false;
    /* D174: for a true BRACKETING delimiter pair (open != close, e.g.
       q(...), qq[...], qx<...>) real Perl balances nested occurrences
       of the SAME pair — qq(hello (world) foo) must stop at the
       outer ')', not the first one — exactly like the existing
       qq{...} scanner (a separate, hand-rolled loop) already does for
       braces specifically. This generic readString() had no such
       tracking at all for the non-brace bracketing delimiters, since
       it only ever received the single close character and treated
       the first occurrence of it as the end — confirmed broken for
       (), [], and <> via q(hello (world) foo) (real Perl: "hello
       (world) foo"; perlc: hard parse error, ran off past the
       intended end into the surrounding code). A non-zero
       `openDelim` different from `delim` enables depth tracking. */
    int depth = 1;
    bool tracking = openDelim != 0 && openDelim != delim;
    strCode_ = 0; strCodePending_ = false;
    while (pos_ < src_.size()) {
        char c = src_[pos_];
        if (tracking && c == openDelim) depth++;
        if (c == delim) {
            if (tracking && --depth > 0) { raw += c; pos_++; continue; }
            pos_++; break;
        }
        if (c == '\\' && pos_ + 1 < src_.size()) {
            pos_++;
            char esc = src_[pos_++];
            if (!interpolates) {
                /* Non-interpolating (single-quoted-style) string: real Perl
                   only recognizes \\ (literal backslash) and \<delim>
                   (literal delimiter, e.g. \' inside '...') as escapes —
                   every other backslash sequence stays literal, as both
                   characters (\n in 'a\nb' is the two characters '\' 'n',
                   NOT a newline). */
                if (esc == '\\' || esc == delim) raw += esc;
                else { raw += '\\'; raw += esc; }
                continue;
            }
            appendEscape(esc, raw, wide);
            continue;
        }
        if (c == '\n') line_++;
        noteStrChar(c, pos_ + 1 < src_.size() ? src_[pos_ + 1] : 0);
        raw += c;
        pos_++;
    }
    /* For double-quoted strings, we store the raw content with $ intact —
       the parser handles interpolation by calling splitInterp() */
    Token t{TK::STRING, raw, line_};
    t.wide = wide;
    return t;
}

/* Double-quoted escape sequences, shared by readString and the qq{...}
   balanced-brace scanner (which previously had its own, smaller switch
   with no \x at all). D154 adds \x{HEX}, one-digit \xH, bare \x (NUL)
   and octal \NNN; a \x{...} above 0xFF is UTF-8 encoded and marks the
   literal wide (a character string). */
void Lexer::appendEscape(char esc, std::string &raw, bool &wide) {
    auto hexv = [](char h) -> int {
        if (h >= '0' && h <= '9') return h - '0';
        if (h >= 'a' && h <= 'f') return h - 'a' + 10;
        if (h >= 'A' && h <= 'F') return h - 'A' + 10;
        return -1;
    };
    auto putCode = [&](unsigned long cp) {
        if (cp < 0x100) {
            /* D351: a REAL 0x02 byte produced by an escape (\x02, \x{2},
               octal \002) collides with the D51 escaped-literal marker
               parseStringInterp keys on: the scanner consumed the byte as
               a marker and dropped it ("\x01\x02\x03" lost its 0x02), and
               a real 0x02 immediately before an interpolation trigger
               suppressed the trigger ("\x02\$q" lost the literal $q).
               Encode a real 0x02 as marker + self: the scanner's "emit
               the next byte literally, skip both" rule decodes the pair
               back to one 0x02, and anything after it is rescanned fresh.
               Every appendEscape caller produces a buffer that reaches
               parseStringInterp (dq strings, qq{...}/qq<delim>, qx,
               interpolating heredocs via processEscapes); the
               non-interpolating forms (single quotes, q{...}, <<'EOT')
               never call this, so their raw bytes are untouched. */
            if (cp == 0x02) { raw += '\x02'; raw += '\x02'; return; }
            raw += (char)cp; return;
        }
        wide = true;
        if (cp < 0x800) {
            raw += (char)(0xC0 | (cp >> 6));
            raw += (char)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            raw += (char)(0xE0 | (cp >> 12));
            raw += (char)(0x80 | ((cp >> 6) & 0x3F));
            raw += (char)(0x80 | (cp & 0x3F));
        } else {
            raw += (char)(0xF0 | (cp >> 18));
            raw += (char)(0x80 | ((cp >> 12) & 0x3F));
            raw += (char)(0x80 | ((cp >> 6) & 0x3F));
            raw += (char)(0x80 | (cp & 0x3F));
        }
    };
    switch (esc) {
        case 'n':  raw += '\n'; break;
        case 't':  raw += '\t'; break;
        case 'r':  raw += '\r'; break;
        case 'f':  raw += '\f'; break;
        case 'b':  raw += '\b'; break;
        case 'a':  raw += '\a'; break;
        case 'e':  raw += '\x1b'; break;
        case '0': case '1': case '2': case '3':
        case '4': case '5': case '6': case '7': {
            /* octal: up to 3 digits including this one */
            unsigned long v = (unsigned long)(esc - '0');
            for (int k = 0; k < 2 && peek() >= '0' && peek() <= '7'; k++) {
                v = v * 8 + (unsigned long)(peek() - '0');
                pos_++;
            }
            putCode(v);
            break;
        }
        case 'x': {
            if (peek() == '{') {
                size_t close = src_.find('}', pos_);
                if (close != std::string::npos) {
                    unsigned long v = 0;
                    for (size_t k = pos_ + 1; k < close; k++) {
                        int d = hexv(src_[k]);
                        if (d < 0) { if (src_[k] == '_' || src_[k] == ' ') continue; break; }
                        v = v * 16 + (unsigned long)d;
                    }
                    pos_ = close + 1;
                    putCode(v);
                    break;
                }
            }
            unsigned long v = 0;
            int n = 0;
            while (n < 2 && hexv(peek()) >= 0) { v = v * 16 + (unsigned long)hexv(peek()); pos_++; n++; }
            putCode(v);   /* bare \x (no digits) is NUL, like perl */
            break;
        }
        case '\\': raw += '\\'; break;
        case '\'': raw += '\''; break;
        case '"':  raw += '"';  break;
        /* D51: \$ and \@ keep a \x02 marker so parseStringInterp can tell
           an escaped literal from a real interpolation trigger. */
        case '$':  raw += '\x02'; raw += '$'; break;
        case '@':  raw += '\x02'; raw += '@'; break;
        default:
            /* #11: perl drops the backslash of an unrecognized
               non-word escape ("\\\(bu" is \(bu, "\." is "."). `{ [ - :`
               after a variable stop a subscript, an arrow or a package
               name: they get the D51 \x02 escaped-literal marker. */
            if (strCode_ > 0) { raw += '\\'; raw += esc; break; }
            if (esc == '{' || esc == '[' || esc == '-' || esc == ':') {
                raw += '\x02'; raw += esc;
                break;
            }
            if (!isalnum((unsigned char)esc) && esc != '_' &&
                !isspace((unsigned char)esc) && (unsigned char)esc < 0x80) {
                raw += esc;
                break;
            }
            raw += '\\'; raw += esc; break;
    }
}

Token Lexer::readIdent(bool keywordize) {
    /* D46: do NOT swallow a lone ':' (ternary / labels). Only absorb
       package separators as the two-char sequence '::'. Previously
       `while (... || peek()==':')` turned `$y:"str"` into IDENT "y:"
       and ate the ternary colon. */
    size_t start = pos_;
    /* D299b: a non-ASCII (UTF-8) byte continues an identifier (`café`) */
    while (isalnum((unsigned char)peek()) || peek() == '_' || (unsigned char)peek() >= 0x80) pos_++;
    while (peek() == ':' && peek(1) == ':') {
        pos_ += 2;
        while (isalnum((unsigned char)peek()) || peek() == '_' || (unsigned char)peek() >= 0x80) pos_++;
    }
    std::string text = src_.substr(start, pos_ - start);
    /* keywordize=false: the word is a variable name right after a sigil
       ($last / @next / %redo), which is never a keyword in Perl. Lexing
       it as one broke the `/`-and-`%` regex-vs-value heuristic: `$last //
       1` left KW_LAST as the previous token, so `//` lexed as an empty
       regex (regex allowed after a keyword) instead of defined-or — a
       hard parse error. */
    if (keywordize) {
        auto it = KEYWORDS.find(text);
        if (it != KEYWORDS.end()) return {it->second, text, line_};
    }
    return {TK::IDENT, text, line_};
}

Token Lexer::readRegex() {
    return readRegexDelim('/', '/', false);
}

Token Lexer::readRegexDelim(char open, char close, bool paired) {
    /* pos_ is just past the opening delimiter. */
    std::string pattern;
    int depth = 1;
    while (pos_ < src_.size()) {
        char c = src_[pos_];
        if (c == '\\' && pos_ + 1 < src_.size()) {
            /* Pass every backslash-escaped sequence through to PCRE2
               unchanged (both characters) — \\ (literal backslash), \d
               (digit class), \s, \/ (escaped delimiter — redundant but
               harmless for PCRE2, which allows backslash-escaping any
               non-alphanumeric character), etc. */
            pattern += c;
            pattern += src_[++pos_];
            pos_++;
            continue;
        }
        if (paired) {
            if (c == open) depth++;
            else if (c == close) {
                if (--depth == 0) { pos_++; break; }
            }
        } else if (c == close) { pos_++; break; }
        if (c == '\n') line_++;
        pattern += c;
        pos_++;
    }
    std::string flags;
    while (pos_ < src_.size() && isalpha(src_[pos_])) flags += src_[pos_++];
    return {TK::REGEX, pattern + "\x01" + flags, line_};
}

Token Lexer::readHeredoc() {
    /* pos_ is just past the second '<'. Handle <<IDENT, <<"IDENT", <<'IDENT',
       and the D104 indented forms <<~IDENT / <<~"IDENT" / <<~'IDENT'
       (Perl 5.26+) — the '~' must be checked before the quote/identifier
       scan below, since it appears immediately after the second '<'. */
    bool indented = false;
    if (pos_ < src_.size() && src_[pos_] == '~') { indented = true; pos_++; }
    /* D165: `<< "EOT"` / `<<~ "EOT"` — real Perl allows (and tolerates
       in practice) whitespace between `<<`/`<<~` and a QUOTED
       delimiter (verified: `print <<   "QQ";` works). It does NOT
       allow this for the bare-identifier form (`<< EOT` with a space
       is a hard "Use of bare << to mean <<"" is forbidden" error in
       real Perl) — so only skip the whitespace here when it's
       followed by a quote char; otherwise leave it untouched so the
       bareword-delimiter scan below behaves exactly as before. */
    {
        size_t wsSave = pos_;
        while (pos_ < src_.size() && (src_[pos_] == ' ' || src_[pos_] == '\t')) pos_++;
        if (!(pos_ < src_.size() && (src_[pos_] == '"' || src_[pos_] == '\'')))
            pos_ = wsSave;
    }
    bool interp = true;
    char quote  = 0;
    if (pos_ < src_.size() && (src_[pos_] == '"' || src_[pos_] == '\'')) {
        quote  = src_[pos_++];
        interp = (quote == '"');
    }
    /* read delimiter name. D176: a QUOTED heredoc delimiter
       (<<'!END!', <<"TAG WITH SPACES") allows ANY character up to the
       closing quote in real Perl — not just alnum/underscore, which
       this scan previously enforced even for the quoted form. Found
       recurring across two separate real-script surveys: a real
       /usr/lib/.../Config_heavy.pl (Perl's own generated Config.pm
       support file!) uses `our $summary = <<'!END!';`. The bareword
       (unquoted) form keeps the stricter alnum/underscore-only scan —
       real Perl's own bareword-identifier rule for that form is
       unchanged. */
    std::string delim;
    if (quote) {
        while (pos_ < src_.size() && src_[pos_] != quote && src_[pos_] != '\n')
            delim += src_[pos_++];
    } else {
        while (pos_ < src_.size() && (isalnum((unsigned char)src_[pos_]) || src_[pos_] == '_'))
            delim += src_[pos_++];
    }
    if (delim.empty())
        return {TK::EOF_TOK, "", line_}; /* not a heredoc — caller handles */
    /* A digit-leading unquoted delimiter (`1<<5`) is the left-shift
       operator in real Perl (verified: `print 1<<5` → 32), not a heredoc
       with terminator "5" — heredocs need a bareword identifier or a
       quoted string. Rewind to just after '<<' and let the caller emit
       LSHIFT. Only bareword letters/underscore continue as heredocs. */
    if (!quote && (isdigit((unsigned char)delim[0]))) {
        pos_ -= delim.size();
        return {TK::EOF_TOK, "", line_}; /* not a heredoc — caller handles */
    }
    if (quote && pos_ < src_.size() && src_[pos_] == quote)
        pos_++; /* consume closing quote */

    /* locate end of current line */
    size_t lineEnd = pos_;
    while (lineEnd < src_.size() && src_[lineEnd] != '\n') lineEnd++;

    /* D193: several heredocs in one statement (`cond ? <<'EOT' : <<'EOT'`,
       the shape in /usr/bin/perlbug) stack their bodies in source order
       after that line. A later marker on this same line must start where
       the previous body ended, not at the first line after the statement
       again — otherwise the second body is left in the token stream and
       parsed as code (`unexpected token '.'`). */
    size_t bodyStart;
    if (pendingHeredocPos_)
        bodyStart = pendingHeredocPos_;
    else
        bodyStart = (lineEnd < src_.size()) ? lineEnd + 1 : lineEnd;

    /* collect heredoc body from subsequent lines. For the indented form,
       the terminator line may itself be preceded by whitespace — match it
       with that leading whitespace stripped, and remember the stripped
       prefix so it can be removed from every body line below (real Perl's
       `<<~IDENT` strips the terminator line's own indentation from the
       whole body). */
    size_t p = bodyStart;
    std::string body;
    std::string indentPrefix;
    int extraLines = 0;
    while (p < src_.size()) {
        size_t ls = p;
        while (p < src_.size() && src_[p] != '\n') p++;
        std::string ln = src_.substr(ls, p - ls);
        if (p < src_.size()) p++; /* skip \n */
        extraLines++;
        if (indented) {
            size_t ws = 0;
            while (ws < ln.size() && (ln[ws] == ' ' || ln[ws] == '\t')) ws++;
            if (ln.substr(ws) == delim) { indentPrefix = ln.substr(0, ws); break; }
        } else if (ln == delim) {
            break; /* terminator line */
        }
        body += ln + "\n";
    }

    if (indented && !indentPrefix.empty()) {
        /* strip indentPrefix (or as much of it as a given line actually
           has, permissively — real Perl fatal-errors on a body line less
           indented than the terminator; we just strip what matches) from
           every body line. */
        std::string stripped;
        size_t bp = 0;
        while (bp < body.size()) {
            size_t nl = body.find('\n', bp);
            if (nl == std::string::npos) nl = body.size();
            std::string ln = body.substr(bp, nl - bp);
            size_t k = 0;
            while (k < indentPrefix.size() && k < ln.size() && ln[k] == indentPrefix[k]) k++;
            stripped += ln.substr(k);
            stripped += '\n';
            bp = nl + 1;
        }
        body = stripped;
    }

    /* after the current line's \n is consumed, jump past every heredoc
       body queued on this line. Line count accumulates; the jump adds it
       once. */
    pendingHeredocPos_    = p;
    pendingHeredocLines_ += extraLines;

    if (interp) {
        /* D154: <<"EOT" / <<EOT bodies are double-quoted strings — process
           their escapes (\t, \n, \$, \x{..}, ...); they used to stay
           literal (a\tb printed as a backslash-t). */
        bool wide = false;
        body = processEscapes(body, wide);
        Token t{TK::STRING, "\x01" + body, line_};
        t.wide = wide;
        return t;
    }
    return {TK::STRING, body, line_};
}

std::string Lexer::processEscapes(const std::string &in, bool &wide) {
    Lexer tmp(in);
    std::string out;
    while (tmp.pos_ < tmp.src_.size()) {
        char c = tmp.src_[tmp.pos_];
        if (c == '\\' && tmp.pos_ + 1 < tmp.src_.size()) {
            tmp.pos_++;
            char esc = tmp.src_[tmp.pos_++];
            tmp.appendEscape(esc, out, wide);
            continue;
        }
        tmp.noteStrChar(c, tmp.pos_ + 1 < tmp.src_.size() ? tmp.src_[tmp.pos_ + 1] : 0);
        out += c;
        tmp.pos_++;
    }
    return out;
}

Token Lexer::readSubst() {
    /* pos_ is just past 's' and the opening delimiter. Supports:
       s/pat/repl/flags, s!pat!repl!, s{pat}{repl}, s(pat)(repl), etc. */
    char open = src_[pos_ - 1]; /* delimiter just consumed by caller */
    char close = open;
    bool paired = false;
    if      (open == '{') { close = '}'; paired = true; }
    else if (open == '(') { close = ')'; paired = true; }
    else if (open == '[') { close = ']'; paired = true; }
    else if (open == '<') { close = '>'; paired = true; }

    auto readSection = [&](char delim) {
        std::string s;
        int depth = 1;
        while (pos_ < src_.size()) {
            char c = src_[pos_];
            if (c == '\\' && pos_ + 1 < src_.size()) {
                s += c; s += src_[++pos_]; pos_++; continue;
            }
            if (paired) {
                if (c == open) depth++;
                else if (c == delim) {
                    if (--depth == 0) { pos_++; break; }
                }
            } else if (c == delim) { pos_++; break; }
            if (c == '\n') line_++;
            s += c; pos_++;
        }
        return s;
    };
    std::string pattern = readSection(close);
    /* skip optional whitespace between sections for paired delims */
    if (paired) {
        while (pos_ < src_.size() && (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\n')) {
            if (src_[pos_] == '\n') line_++;
            pos_++;
        }
        if (pos_ < src_.size()) {
            char o2 = src_[pos_++];
            char c2 = o2;
            if      (o2 == '{') c2 = '}';
            else if (o2 == '(') c2 = ')';
            else if (o2 == '[') c2 = ']';
            else if (o2 == '<') c2 = '>';
            open = o2; close = c2;
            paired = (c2 != o2);
        }
    }
    std::string repl = readSection(close);
    std::string flags;
    while (pos_ < src_.size() && isalpha(src_[pos_])) flags += src_[pos_++];
    return {TK::SUBST, pattern + "\x01" + repl + "\x01" + flags, line_};
}

/* D299: does the `}` at toks[rb] close a subscript (`$h{a}`, `->{a}`,
   `$h{a}{b}`) or a sigil deref block (`${$r}`, `@{...}`) — a value — rather
   than a code block or an anonymous hash? */
static bool rbraceEndsValue(const std::vector<Token> &toks, size_t rb) {
    for (int guard = 0; guard < 64; guard++) {
        long depth = 0;
        long m = (long)rb;
        for (; m >= 0; m--) {
            if (toks[m].kind == TK::RBRACE) depth++;
            else if (toks[m].kind == TK::LBRACE && --depth == 0) break;
        }
        if (m <= 0) return false;
        TK b = toks[m - 1].kind;
        if (b == TK::SCALAR || b == TK::ARRAY || b == TK::HASH ||
            b == TK::ARROW || b == TK::RBRACKET)
            return true;
        if (b == TK::IDENT && m >= 2) {
            TK s2 = toks[m - 2].kind;
            return s2 == TK::SCALAR || s2 == TK::ARRAY || s2 == TK::HASH;
        }
        if (b != TK::RBRACE) return false;
        rb = (size_t)(m - 1);      /* `}{`: a subscript iff the group before is a value */
    }
    return false;
}

std::vector<Token> Lexer::tokenize() {
    std::vector<Token> toks;

    /* D128: stamp every token with this lexer's source-file registry tag.
       Done at the two exits (rather than at each of the ~80 push sites)
       so no token — current or future — can escape untagged; stamping an
       already-stamped token is a no-op. Tokens are only stamped when this
       lexer has a source name (fileTag_ != nullptr); nameless lexers (the
       synthetic-fragment ones in codegen) leave tokens untagged so errors
       keep the legacy main-script format. */
    auto stampFile = [&](std::vector<Token> &v) {
        if (fileTag_)
            for (auto &t : v) t.file = fileTag_;
    };

    /* D121: $::name / @::arr / %::hash — Perl's shorthand for an explicit
       main::name package-qualified variable (a bare :: prefix meaning
       "main"). Only readIdent()'s own :: handling existed before this,
       and that only fires once an identifier has already started with a
       letter/underscore — a leading :: right after the sigil never
       reaches it at all. Synthesizes the same IDENT token a written-out
       "main::name" would produce, so every downstream consumer (parser,
       codegen) needs no changes. */
    auto tryReadMainColonIdent = [&]() -> bool {
        if (pos_ + 2 < src_.size() && src_[pos_] == ':' && src_[pos_ + 1] == ':' &&
            (isalpha((unsigned char)src_[pos_ + 2]) || src_[pos_ + 2] == '_')) {
            pos_ += 2;
            std::string name = "main::";
            while (pos_ < src_.size() && (isalnum((unsigned char)src_[pos_]) || src_[pos_] == '_'))
                name += src_[pos_++];
            while (pos_ + 1 < src_.size() && src_[pos_] == ':' && src_[pos_ + 1] == ':') {
                pos_ += 2;
                name += "::";
                while (pos_ < src_.size() && (isalnum((unsigned char)src_[pos_]) || src_[pos_] == '_'))
                    name += src_[pos_++];
            }
            /* D121: $::name / %::hash — D110: @::arr (the sigil branch's
               tryReadMainColonIdent call used to be $-only in practice) */
            toks.push_back({TK::IDENT, name, line_});
            return true;
        }
        return false;
    };

    while (pos_ < src_.size()) {
        char c = peek();

        /* whitespace */
        if (c == ' ' || c == '\t' || c == '\r') { advance(); continue; }
        if (c == '\n') {
            advance();
            if (pendingHeredocPos_) {
                pos_   = pendingHeredocPos_;
                line_ += pendingHeredocLines_;
                pendingHeredocPos_   = 0;
                pendingHeredocLines_ = 0;
            }
            continue;
        }

        /* POD: =pod / =head1 / … at column 0 until =cut */
        if (c == '=' && (pos_ == 0 || src_[pos_ - 1] == '\n') &&
            isalpha((unsigned char)peek(1))) {
            while (pos_ < src_.size()) {
                if (src_[pos_] == '\n') line_++;
                /* look for =cut at start of a line */
                if ((pos_ == 0 || src_[pos_ - 1] == '\n') &&
                    pos_ + 4 <= src_.size() &&
                    src_[pos_] == '=' && src_[pos_+1] == 'c' &&
                    src_[pos_+2] == 'u' && src_[pos_+3] == 't' &&
                    (pos_ + 4 == src_.size() ||
                     !isalnum((unsigned char)src_[pos_+4]))) {
                    skipLineComment(); /* rest of =cut line */
                    break;
                }
                pos_++;
            }
            continue;
        }

        /* shebang line */
        if (c == '#' && line_ == 1 && pos_ == 0) {
            skipLineComment(); continue;
        }

        /* comments */
        if (c == '#') { skipLineComment(); continue; }

        /* numbers */
        if (isdigit(c)) { toks.push_back(readNumber()); continue; }

        /* strings */
        if (c == '"') {
            /* mark as double-quoted so parser can interpolate */
            Token t = readString('"', /*interpolates=*/true);
            t.kind = TK::STRING;
            /* prefix with \x01 to distinguish dq from sq in parser */
            t.text = "\x01" + t.text;
            toks.push_back(t);
            continue;
        }
        if (c == '\'') { toks.push_back(readString('\'', /*interpolates=*/false)); continue; }

        /* backtick command `cmd` */
        if (c == '`') {
            /* D161: this used to be a separate raw character-copy loop
               with ZERO escape processing — \$/\@ (meant to protect a
               literal $/@ from Perl's own interpolation before the
               text reaches the shell) passed through completely
               unhandled, so `` `echo "\$x hello"` `` both interpolated
               $x to its value AND left a stray literal backslash in
               front of it, instead of real Perl's `\$x` → literal
               `$x` for the shell to see. Now reuses readString's
               shared escape/appendEscape handling — the exact same
               path "..." literals already use, including \$/\@'s
               \x02 marker that parseStringInterp recognizes. */
            Token t = readString('`', /*interpolates=*/true);
            t.kind = TK::BACKTICK;
            /* prefix \x01 so parser treats content like a dq string (interpolation) */
            t.text = "\x01" + t.text;
            toks.push_back(t);
            continue;
        }

        /* D65: a bare `$`/`@`/`%` sigil is tokenized as its own, separate
           single-character token (just "$", "@", or "%") without
           consuming the identifier that follows — the *next* loop
           iteration reads that identifier via the generic isalpha(c)
           path further down. This means a variable *name* that happens
           to start with "q"/"qq"/"qw" (e.g. $qqfoo — a plain variable,
           not a quote operator; $q{key} for a variable literally named
           "q"; $qw{key}/%qw for one named "qw") would otherwise be
           caught by the q/qq/qw checks below — which exist for fresh
           expression-start quote-like operators — silently
           misinterpreting the variable name (or part of it) as a
           quote-like operator instead. Confirmed this is what was
           happening: $qqfoo produced spurious parse errors, and
           $q{key}/$qw{key}/%qw (bare, not string-interpolated) silently
           evaluated to the wrong value entirely (including the hash
           *declaration* `my %qw = (...)` itself, whose "qw" was mistaken
           for a qw()-list operator). Guard: a name immediately following
           a bare sigil token is always a plain identifier, never a
           quote-like operator. */
        bool afterSigil = !toks.empty() &&
            (toks.back().kind == TK::SCALAR || toks.back().kind == TK::ARRAY ||
             toks.back().kind == TK::HASH) &&
            toks.back().text.size() == 1;
        /* A word right after `sub`, `->`, or an adjacent `&` names a sub
           or method: `sub m { }`, `$o->s`, `&y(1)`, `\&q`. None of
           m/s/y/tr/q/qq/qw/qr/qx is a quote operator there. */
        bool subNameCtx = !toks.empty() &&
            (toks.back().kind == TK::KW_SUB || toks.back().kind == TK::ARROW ||
             (toks.back().kind == TK::AND && pos_ > 0 && src_[pos_ - 1] == '&'));
        bool noQuoteOp = afterSigil || subNameCtx;
        /* `qq => 1`, `qw=>1`, `$h{qq}`: after optional blanks, a fat comma
           or a closer means the word is a bareword key, not qq//qw(). */
        auto bareKeyAt = [&](size_t off) {
            while (peek(off) == ' ' || peek(off) == '\t') off++;
            char d = peek(off);
            return (d == '=' && peek(off + 1) == '>') ||
                   d == '}' || d == ']' || d == ')';
        };

        /* qw(...) – quote-word list. Real Perl allows whitespace
           (including newlines) between 'qw' and the delimiter
           (`qw (...)` / `qw(\n  a\n  b\n)` — Encode/Alias.pm's exact
           shape); previously the delimiter had to be adjacent, so a
           space made close=' ' and swallowed the rest of the file. */
        if (!noQuoteOp && c == 'q' && peek(1) == 'w' && !isalnum(peek(2)) && peek(2) != '_' &&
            !bareKeyAt(2)) {
            pos_ += 2; /* skip 'qw' */
            while (pos_ < src_.size() && (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\n')) {
                if (src_[pos_] == '\n') line_++;
                pos_++;
            }
            char open = peek();
            char close = (open == '(') ? ')' : (open == '[') ? ']' :
                         (open == '{') ? '}' : (open == '<') ? '>' : open;
            pos_++; /* skip opening delimiter */
            std::string words;
            /* D199: balanced-brace/bracket/paren tracking for qw delimiters
               that support nesting (the same pairs q/qq use). Without this,
               `qw[a[b]c]` stops at the first `]` and swallows `c]`. */
            int depth = 1;
            /* D217: a same-character delimiter (qw/.../, qw!...!, qw#...#)
               does not nest. The old loop incremented depth on every
               `open` before testing `close`, so when open==close the
               closer never won and the scan ran to EOF (`expected ) but
               got ''` on the last line). Bracket pairs still nest
               (`qw[a[b]c]`, D199). q/qq already do this in readString. */
            bool nest = (open != close);
            while (pos_ < src_.size() && depth > 0) {
                char ch = src_[pos_];
                if (ch == '\\' && pos_+1 < src_.size()) {
                    words += ch; words += src_[pos_+1]; pos_ += 2; continue;
                }
                if (nest && ch == open) depth++;
                else if (ch == close) {
                    if (--depth == 0) { pos_++; break; }
                }
                if (ch == '\n') line_++;
                words += ch; pos_++;
            }
            toks.push_back({TK::QWORDS, words, line_}); continue;
        }

        /* q{} qq{} — with balanced-brace support.
           D60: also recognize bare q/qq with a non-brace delimiter —
           `q(...)`, `q[...]`, `q<...>`, `q/.../` were previously only
           reachable via qq(...) et al; a bare single-q with one of these
           delimiters fell through to ordinary bareword lexing entirely.
           Deliberately restricted to this small, unambiguous bracket/
           slash set rather than "any non-alnum punctuation": `q`, being
           a single short letter, appears immediately before many other
           punctuation characters in entirely unrelated contexts — most
           importantly a hash-subscript bareword key (`$h{q}`, where
           peek(1) is '}') — and treating those as quote-delimiter starts
           would silently break such existing, unrelated code. Bracket/
           slash delimiters carry no such risk: '(' '[' '<' '/' never
           legitimately follow a bareword `q` in valid Perl outside the
           quote-like-operator meaning. */
        auto isQDelimStart = [](char ch) {
            /* Real Perl accepts almost any non-alphanumeric, non-whitespace
               character as a q/qq delimiter (q!..!, q%..%, q#..#, q$..$,
               even q,..,). Only the commonest ones used to be accepted,
               which broke real-world modules (Encode/Alias.pm's q$...$).
               Closers } ] > ) and = are excluded exactly like qw()'s own
               guard (D60's regression: `$h{q}` must stay a bareword key —
               real Perl also refuses `q}`-style openers). */
            return ch && !isalnum((unsigned char)ch) && ch != '_' &&
                   ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r' &&
                   ch != '}' && ch != ']' && ch != ')' && ch != '>' &&
                   ch != '='; /* q=..= conflicts with POD/directives */
        };
        /* D65: unlike qw's existing `!isalnum(peek(2)) && peek(2) != '_'`
           guard above, the "qq" branch here had NO check at all that the
           character after "qq" looks like a genuine delimiter — it
           unconditionally treated whatever followed as the delimiter,
           even an ordinary alphanumeric/underscore character. That's how
           an identifier like "qqfoo" (peek(2)=='f') or "qq_slash"
           (peek(2)=='_') got misparsed as qq with a bizarre single-letter
           delimiter, scanning far ahead for another occurrence of that
           same letter and corrupting the token stream. Mirrors qw's own
           guard now. */
        auto isQQDelim = [](char ch) {
            return ch != '\0' && !isalnum((unsigned char)ch) && ch != '_';
        };
        if (!noQuoteOp && c == 'q' &&
            (peek(1) == '{' || (peek(1) == 'q' && isQQDelim(peek(2)) && !bareKeyAt(2)) ||
             isQDelimStart(peek(1)))) {
            bool dq = (peek(1) == 'q');
            /* Only 'q' itself is skipped here when the delimiter is a
               real punctuation character (not part of "qq") — the
               delimiter itself must stay in place for the peek()=='{'
               check and the qopen/qclose fallback just below to see it.
               For genuine "qq", both letters are skipped, landing on the
               delimiter that follows them instead. */
            pos_ += (dq ? 2 : 1);
            /* `qq {..}` / `qq (..)`: blanks before the delimiter. */
            if (dq && (peek() == ' ' || peek() == '\t')) {
                size_t b = 0;
                while (peek(b) == ' ' || peek(b) == '\t') b++;
                char d = peek(b);
                if (d && !isalnum((unsigned char)d) && d != '_' && d != '#' &&
                    d != '\n' && d != '\r')
                    pos_ += b;
            }
            if (peek() == '{') {
                pos_++; /* skip '{' */
                /* balanced brace scan */
                std::string raw;
                bool qqWide = false;
                int depth = 1;
                strCode_ = 0; strCodePending_ = false;
                while (pos_ < src_.size() && depth > 0) {
                    char ch = src_[pos_];
                    if (ch == '\\' && pos_+1 < src_.size()) {
                        char esc = src_[pos_+1]; pos_ += 2;
                        if (!dq) {
                            /* q{...}: only \\ and escaped braces are special */
                            if (esc == '\\' || esc == '{' || esc == '}') raw += esc;
                            else { raw += '\\'; raw += esc; }
                            continue;
                        }
                        /* D154: qq{...} shares readString's escape set */
                        if (esc == '{' || esc == '}') raw += esc;
                        else appendEscape(esc, raw, qqWide);
                        continue;
                    }
                    if (ch == '{') depth++;
                    else if (ch == '}') { if (--depth == 0) { pos_++; break; } }
                    if (ch == '\n') line_++;
                    noteStrChar(ch, pos_ + 1 < src_.size() ? src_[pos_ + 1] : 0);
                    raw += ch; pos_++;
                }
                Token t{TK::STRING, dq ? "\x01" + raw : raw, line_};
                t.wide = qqWide;
                toks.push_back(t); continue;
            }
            /* q<delim>...<delim> / qq<delim>...<delim> with a non-'{'
               delimiter, e.g. qq(...), q[...], qq/.../ — the closing
               delimiter must match the actual opening one (mirroring
               qw()'s open->close mapping above); this previously
               hardcoded '}' regardless, silently corrupting/losing
               qq(...)-style strings entirely (confirmed: qq(hello world)
               produced no output at all, since the scan for a literal
               '}' that never appears ran off past the intended end). */
            char qopen  = peek();
            char qclose = (qopen == '(') ? ')' : (qopen == '[') ? ']' :
                          (qopen == '{') ? '}' : (qopen == '<') ? '>' : qopen;
            Token t = readString(qclose, /*interpolates=*/dq, /*openDelim=*/qopen);
            if (dq) t.text = "\x01" + t.text;
            toks.push_back(t); continue;
        }

        /* qx(CMD) / qx{CMD} / qx/CMD/ — command execution, the exact
           same semantics as backticks `` `CMD` `` (real Perl treats
           them as two spellings of one operator). D161: previously
           not recognized AT ALL (a hard parse error, "String found
           where operator expected") — qx(...) just fell through to
           being read as a bareword `qx` call followed by a parenthesized
           expression. Mirrors qq's own delimiter handling one level up
           (including the `{...}` nested-brace-depth scan) since qx is
           semantically "qq-style interpolating text whose result
           executes as a shell command", not a separate feature —
           producing a TK::BACKTICK token so it reuses every bit of the
           backtick codegen/interpolation path unchanged (including the
           \$/\@ escape fix just above). `qx` itself is never a valid
           bareword sigil/arrow target, so no afterSigil/afterArrow
           guard is needed the way q/qq/qr/m/s/tr all carry one for
           their single-letter names ($q, ->q, etc.) — "qx" as an
           identifier prefix is already a vanishingly rare, and this
           still only fires when a genuine delimiter character follows. */
        if (!noQuoteOp && c == 'q' && peek(1) == 'x') {
            size_t lookQx = 2;
            while (peek(lookQx) == ' ' || peek(lookQx) == '\t') lookQx++;
            char dQx = peek(lookQx);
            bool closerDelimQx = (dQx == '}' || dQx == ']' || dQx == ')' || dQx == '>');
            bool fatCommaQx = (dQx == '=' && peek(lookQx + 1) == '>');
            if (!closerDelimQx && !fatCommaQx &&
                dQx != '\0' && !isalnum((unsigned char)dQx) && dQx != '_' &&
                dQx != ' ' && dQx != '\t' && dQx != '\n' && dQx != '\r') {
                pos_ += lookQx; /* skip 'qx' and optional whitespace */
                if (peek() == '{') {
                    pos_++; /* skip '{' */
                    std::string raw;
                    bool qxWide = false;
                    int depth = 1;
                    strCode_ = 0; strCodePending_ = false;
                    while (pos_ < src_.size() && depth > 0) {
                        char ch = src_[pos_];
                        if (ch == '\\' && pos_ + 1 < src_.size()) {
                            char esc = src_[pos_ + 1]; pos_ += 2;
                            if (esc == '{' || esc == '}') raw += esc;
                            else appendEscape(esc, raw, qxWide);
                            continue;
                        }
                        if (ch == '{') depth++;
                        else if (ch == '}') { if (--depth == 0) { pos_++; break; } }
                        if (ch == '\n') line_++;
                        noteStrChar(ch, pos_ + 1 < src_.size() ? src_[pos_ + 1] : 0);
                        raw += ch; pos_++;
                    }
                    toks.push_back({TK::BACKTICK, "\x01" + raw, line_});
                    continue;
                }
                char qxOpen  = peek();
                char qxClose = (qxOpen == '(') ? ')' : (qxOpen == '[') ? ']' :
                               (qxOpen == '<') ? '>' : qxOpen;
                Token t = readString(qxClose, /*interpolates=*/true, /*openDelim=*/qxOpen);
                toks.push_back({TK::BACKTICK, "\x01" + t.text, line_});
                continue;
            }
        }

        /* m/pattern/flags or m{pat}x — any non-word delimiter.
           Not after a bare sigil ($m) or `->` (method named m).
           Closers collide with `$h{m}`. Optional space: `m {pat}`. */
        if (!subNameCtx && c == 'm' && pos_ + 1 < src_.size()) {
            bool afterBareSigil = !toks.empty() &&
                (toks.back().kind == TK::SCALAR || toks.back().kind == TK::ARRAY ||
                 toks.back().kind == TK::HASH) &&
                toks.back().text.size() <= 1;
            bool afterArrow = !toks.empty() && toks.back().kind == TK::ARROW;
            size_t look = 1;
            while (peek(look) == ' ' || peek(look) == '\t') look++;
            char d = peek(look);
            bool closerDelim = (d == '}' || d == ']' || d == ')');
            /* `m =>` / `m=>` is a fat-comma-quoted bareword hash key, not
               m=pattern=. d76: `bless { m => ... }`. */
            bool fatComma = (d == '=' && peek(look + 1) == '>');
            if (!afterBareSigil && !afterArrow && !closerDelim && !fatComma &&
                d != '\0' && !isalnum((unsigned char)d) && d != '_') {
                pos_ += look; /* skip 'm' and optional whitespace */
                pos_++;       /* skip opening delimiter */
                char close = (d == '{') ? '}' : (d == '(') ? ')' :
                             (d == '[') ? ']' : (d == '<') ? '>' : d;
                bool paired = (close != d);
                toks.push_back(readRegexDelim(d, close, paired));
                continue;
            }
        }

        /* qr/pattern/flags — compiled-regex VALUE (real perl's qr//).
           Any non-word delimiter like m//, with the same collision
           guards: not after a bare sigil, not after `->` (a method named
           qr), not a closer delimiter ($h{qr}), and `qr =>` is a
           fat-comma key. */
        if (!subNameCtx && c == 'q' && pos_ + 1 < src_.size() && peek(1) == 'r' &&
            pos_ + 2 < src_.size()) {
            bool afterBareSigil = !toks.empty() &&
                (toks.back().kind == TK::SCALAR || toks.back().kind == TK::ARRAY ||
                 toks.back().kind == TK::HASH) &&
                toks.back().text.size() <= 1;
            bool afterArrow = !toks.empty() && toks.back().kind == TK::ARROW;
            size_t look = 2;
            while (peek(look) == ' ' || peek(look) == '\t') look++;
            char d = peek(look);
            bool closerDelim = (d == '}' || d == ']' || d == ')');
            bool fatComma = (d == '=' && peek(look + 1) == '>');
            if (!afterBareSigil && !afterArrow && !closerDelim && !fatComma &&
                d != '\0' && !isalnum((unsigned char)d) && d != '_') {
                pos_ += look; /* skip 'qr' and optional whitespace */
                pos_++;       /* skip opening delimiter */
                char close = (d == '{') ? '}' : (d == '(') ? ')' :
                             (d == '[') ? ']' : (d == '<') ? '>' : d;
                bool paired = (close != d);
                Token t = readRegexDelim(d, close, paired);
                toks.push_back({TK::QR, t.text, t.line});
                continue;
            }
        }

        /* s/pattern/replacement/flags — any non-word delimiter.
           Not after a bare sigil ($s / @s / %s are variable names).
           Closers `}` `]` `)` are legal-but-vanishingly-rare s/// openers
           and collide with the common hash-key form `$h{s}` (D66 remainder).
           D200: optional whitespace between `s` and the delimiter, like
           `s {pat} {repl}g` (found verbatim in /usr/bin/splain). */
        if (!subNameCtx && c == 's' && pos_ + 1 < src_.size()) {
            size_t look = 1;
            while (look < src_.size() - pos_ &&
                   (src_[pos_ + look] == ' ' || src_[pos_ + look] == '\t'))
                look++;
            if (look < src_.size() - pos_) {
                char d = src_[pos_ + look];
                bool afterBareSigil = !toks.empty() &&
                    (toks.back().kind == TK::SCALAR || toks.back().kind == TK::ARRAY ||
                     toks.back().kind == TK::HASH) &&
                    toks.back().text.size() <= 1;
                bool closerDelim = (d == '}' || d == ']' || d == ')');
                if (!afterBareSigil && !closerDelim &&
                    !isalnum((unsigned char)d) && d != '_' && d != '\0' &&
                    d != ' ' && d != '\t' && d != '\n' && d != '\r' &&
                    d != '=' && d != '>') {
                    pos_ += look + 1; /* skip 's', whitespace, and opening delim */
                    toks.push_back(readSubst());
                    continue;
                }
            }
        }

        /* tr/search/replace/flags  or  y/search/replace/flags —
           any non-word delimiter, matching s/// (real Perl: tr|/|_,
           tr{/}{_}, tr!..! all work; previously only '/' was accepted,
           which made update-xmlcatalog's `$x =~ tr|/|_|;` a hard parse
           error). Same guard as s///: not after a bare sigil, closers
           excluded ($h{tr} collision). */
        {
            bool afterBareSigilTr = subNameCtx || (!toks.empty() &&
                (toks.back().kind == TK::SCALAR || toks.back().kind == TK::ARRAY ||
                 toks.back().kind == TK::HASH) &&
                toks.back().text.size() <= 1);
            /* {y=>1} / {tr=>1}: a bareword hash KEY spelled y/tr — the
               '=>' fatarrow disqualifies the y/// / tr/// operator (real
               perl's tokenizer treats '=>' as the key separator, not a
               delimiter) */
            bool isTr = !afterBareSigilTr &&
                        (c == 't' && peek(1) == 'r' &&
                         peek(2) && !isalnum((unsigned char)peek(2)) &&
                         peek(2) != '_' && peek(2) != ' ' && peek(2) != '\t' &&
                         peek(2) != '\n' && peek(2) != '\r' &&
                         peek(2) != '}' && peek(2) != ']' && peek(2) != ')' &&
                         !(peek(2) == '=' && peek(3) == '>'));
            bool isY  = !afterBareSigilTr &&
                        (c == 'y' && peek(1) && !isalnum((unsigned char)peek(1)) &&
                         peek(1) != '_' && peek(1) != ' ' && peek(1) != '\t' &&
                         peek(1) != '\n' && peek(1) != '\r' &&
                         peek(1) != '}' && peek(1) != ']' && peek(1) != ')' &&
                         !(peek(1) == '=' && peek(2) == '>'));
            if (isTr || isY) {
                char delim = isTr ? peek(2) : peek(1);
                size_t skip = isTr ? 3 : 2;
                pos_ += skip;
                char close = delim;
                if      (delim == '{') close = '}';
                else if (delim == '(') close = ')';
                else if (delim == '[') close = ']';
                else if (delim == '<') close = '>';
                auto readSec = [&](char d) {
                    std::string s;
                    int depth = (close != delim) ? 1 : 0;
                    while (pos_ < src_.size()) {
                        char ch = src_[pos_];
                        if (ch == delim && close != delim) depth++;
                        if (ch == close) {
                            if (close != delim) {
                                if (--depth == 0) { pos_++; break; }
                            } else { pos_++; break; }
                        }
                        if (ch == '\\' && pos_ + 1 < src_.size()) { s += ch; s += src_[++pos_]; pos_++; continue; }
                        s += ch; pos_++;
                    }
                    return s;
                };
                std::string search = readSec(close);
                /* skip optional whitespace between sections for paired delims */
                if (close != delim) {
                    while (pos_ < src_.size() && (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\n')) {
                        if (src_[pos_] == '\n') line_++;
                        pos_++;
                    }
                    if (pos_ < src_.size()) {
                        char o2 = src_[pos_++];
                        close = o2;
                        if      (o2 == '{') close = '}';
                        else if (o2 == '(') close = ')';
                        else if (o2 == '[') close = ']';
                        else if (o2 == '<') close = '>';
                    }
                }
                std::string repl = readSec(close);
                std::string flags;
                while (pos_ < src_.size() && isalpha(src_[pos_])) flags += src_[pos_++];
                toks.push_back({TK::TR, search + "\x01" + repl + "\x01" + flags, line_});
                continue;
            }
        }

        /* identifiers and keywords (D299b: a UTF-8 letter starts one too) */
        if (isalpha(c) || c == '_' || (unsigned char)c >= 0x80) {
            /* A word IMMEDIATELY after a sigil ($x / @x / %x, no gap) is a
               variable name, never a keyword — see readIdent's keywordize
               note. The adjacency check (src_[pos_-1], the same pattern
               the subNameCtx guard below uses) excludes `$@ if $@`: there
               `$@` is SCALAR+ARRAY and the `if` that follows is a fresh
               keyword, not the name of a variable called "@"-something. */
            bool afterSigil = !toks.empty() && pos_ > 0 &&
                (src_[pos_ - 1] == '$' || src_[pos_ - 1] == '@' ||
                 src_[pos_ - 1] == '%') &&
                (toks.back().kind == TK::SCALAR || toks.back().kind == TK::ARRAY ||
                 toks.back().kind == TK::HASH);
            Token t = readIdent(!afterSigil);
            /* __END__ / __DATA__: stop the program; remaining text is <DATA>.
               In the main file both tokens create the DATA handle (perlmod). */
            if (t.text == "__END__" || t.text == "__DATA__") {
                skipLineComment(); /* rest of this line */
                if (pos_ < src_.size() && src_[pos_] == '\n') {
                    pos_++;
                    line_++;
                }
                dataSection_ = src_.substr(pos_);
                hasDataSection_ = true;
                toks.push_back({TK::EOF_TOK, "", line_});
                stampFile(toks);
                return toks;
            }
            /* D299h: `format [NAME] =` at a statement start: the body is
               raw text up to a line holding only "." */
            if (t.kind == TK::KW_FORMAT &&
                (toks.empty() || toks.back().kind == TK::SEMI || toks.back().kind == TK::RBRACE ||
                 toks.back().kind == TK::LBRACE)) {
                size_t p = pos_;
                while (p < src_.size() && (src_[p] == ' ' || src_[p] == '\t')) p++;
                size_t ns = p;
                while (p < src_.size() && (isalnum((unsigned char)src_[p]) || src_[p] == '_' ||
                                           src_[p] == ':')) p++;
                std::string fname = src_.substr(ns, p - ns);
                while (p < src_.size() && (src_[p] == ' ' || src_[p] == '\t')) p++;
                if (p < src_.size() && src_[p] == '=' && (p + 1 >= src_.size() || src_[p + 1] != '=' )) {
                    size_t q = p + 1;
                    while (q < src_.size() && (src_[q] == ' ' || src_[q] == '\t' || src_[q] == '\r')) q++;
                    if (q >= src_.size() || src_[q] == '\n') {
                        int fline = line_;
                        toks.push_back(t);
                        if (!fname.empty()) toks.push_back({TK::IDENT, fname, fline});
                        toks.push_back({TK::ASSIGN, "=", fline});
                        if (q < src_.size()) { q++; line_++; }
                        std::string body;
                        while (q < src_.size()) {
                            size_t e = src_.find('\n', q);
                            std::string ln = src_.substr(q, e == std::string::npos ? std::string::npos : e - q);
                            q = e == std::string::npos ? src_.size() : e + 1;
                            line_++;
                            std::string tr = ln;
                            while (!tr.empty() && (tr.back() == ' ' || tr.back() == '\t' || tr.back() == '\r')) tr.pop_back();
                            if (tr == ".") break;
                            body += ln;
                            body += '\n';
                        }
                        toks.push_back({TK::FORMAT_BODY, body, fline + 1});
                        toks.push_back({TK::SEMI, ";", line_});
                        pos_ = q;
                        continue;
                    }
                }
            }
            toks.push_back(t);
            continue;
        }

        /* sigils — but % after an expression-ending token is modulo */
        if (c == '$' || c == '@') {
            TK k = (c == '$') ? TK::SCALAR : TK::ARRAY;
            pos_++;
            toks.push_back({k, std::string(1, c), line_});
            if (tryReadMainColonIdent()) continue; /* D121: $::name / @::arr — D110: also @::arr (previously only $ and %) */
            /* $#arr — last index of array. D110: the name may be
               package-qualified ($#Other::arr); without the :: handling
               the scan stopped at the bare segment and left "::arr" for
               the parser (hard parse error downstream). Mirrors
               readIdent()'s own :: handling. */
            if (c == '$' && pos_ < src_.size() && src_[pos_] == '#') {
                char nxt = (pos_+1 < src_.size()) ? src_[pos_+1] : 0;
                if (isalpha((unsigned char)nxt) || nxt == '_') {
                    pos_++; /* skip '#' */
                    std::string arrname;
                    while (pos_ < src_.size() && (isalnum((unsigned char)src_[pos_]) || src_[pos_] == '_'))
                        arrname += src_[pos_++];
                    while (pos_ + 1 < src_.size() && src_[pos_] == ':' && src_[pos_ + 1] == ':') {
                        pos_ += 2;
                        arrname += "::";
                        while (pos_ < src_.size() && (isalnum((unsigned char)src_[pos_]) || src_[pos_] == '_'))
                            arrname += src_[pos_++];
                    }
                    toks.back().text = "#" + arrname;
                    continue;
                } else if (nxt == '$' || nxt == '{') {
                    /* D2xx: indirect array last-index — #$ref or $#{$ref}
                       ("last index of an array reference"). The char after
                       '#' is not an identifier, so the fast-path above does
                       not consume the '#'; without this the '#' falls through
                       to the comment scanner and eats the rest of the line,
                       leaving a bare '$' that runs off the token stream. Emit
                       a bare '#' marker token so the token-level parser's
                       indirect branch (parser.cpp) reads the arrayref that
                       follows. */
                    pos_++; /* skip '#' */
                    toks.back().text = "#";
                    continue;
                }
            }
    if (c == '$' && pos_ < src_.size() && src_[pos_] == '+') {
      pos_++;
      toks.back().text = "+";
      continue;
    }
    /* D175: $] — the oldstyle decimal Perl version number. Without
       this, '$' and ']' lexed as two separate tokens (SCALAR then a
       bare RBRACKET), which only "worked" by accident wherever a
       stray RBRACKET happened to be silently tolerated — in practice
       it just silently evaluated to undef/empty everywhere. */
    if (c == '$' && pos_ < src_.size() && src_[pos_] == ']') {
      pos_++;
      toks.back().text = "]";
      continue;
    }
    /* D299h: the format variables $~ $^ $% $= $- $: as one token (not $-[ / $:: ) */
    if (c == '$' && pos_ < src_.size()) {
      char v = src_[pos_];
      char nx = pos_ + 1 < src_.size() ? src_[pos_ + 1] : 0;
      bool fuse = (v == '~') ||
                  (v == '^' && !(isalpha((unsigned char)nx) || nx == '_' || nx == '[' || nx == '{' ||
                                 nx == '?' || nx == ']' || nx == '\\')) ||
                  (v == '%' && nx != '{' && nx != '$' && !isalpha((unsigned char)nx) && nx != '_' && nx != '^' && nx != ':') ||
                  (v == '=' && nx != '=' && nx != '~' && nx != '>') ||
                  (v == '-' && nx != '[' && nx != '>' && nx != '{') ||
                  (v == ':' && nx != ':');
      /* D359: do NOT fuse a `$X` special variable when this `$` is a bare
         sigil in a prototype / sigil list — `sub f ($%)`, `($$%)`
         (Autom4te/Channels.pm `_format_message ($$%)`). There `$`/`%` are
         parameter sigils; fusing `$%` into the format variable swallowed the
         `%`, so parsePrototype saw SCALAR (not HASH) and a `($$%)`/`($%)`
         prototype lost its hash param (false "Too many arguments" at the
         call site). Sigil-list context = the token before this `$` is `(`,
         another sigil, `,`/`;` (prototype separator), or `\`. */
      bool sigilList = toks.size() >= 2 &&
          (toks[toks.size() - 2].kind == TK::LPAREN    ||
           toks[toks.size() - 2].kind == TK::SCALAR    ||
           toks[toks.size() - 2].kind == TK::ARRAY     ||
           toks[toks.size() - 2].kind == TK::HASH      ||
           toks[toks.size() - 2].kind == TK::SEMI      ||
           toks[toks.size() - 2].kind == TK::COMMA     ||
           toks[toks.size() - 2].kind == TK::BACKSLASH);
      if (fuse && !sigilList &&
          !(toks.size() >= 2 && toks[toks.size() - 2].kind == TK::ARROW)) {
        pos_++;
        toks.back().text = std::string(1, v);
        continue;
      }
    }
    /* #11: $) and $( (effective / real group ids) as one token, so the
       paren is not a delimiter: `(split ' ', $) )[0]` (Archive::Tar) */
    /* not in a prototype or after another sigil: `sub f($)`, `($$;$)`,
       `(\$)`, `kill 0, $$)` keep the paren */
    if (c == '$' && pos_ < src_.size() &&
        (src_[pos_] == ')' || src_[pos_] == '(' || src_[pos_] == '<' || src_[pos_] == '>') &&
        !(toks.size() >= 2 && toks[toks.size() - 2].kind == TK::ARROW) &&
        !((src_[pos_] == ')' || src_[pos_] == '(') && toks.size() >= 2 &&
          (toks[toks.size() - 2].kind == TK::LPAREN || toks[toks.size() - 2].kind == TK::SCALAR ||
           toks[toks.size() - 2].kind == TK::SEMI || toks[toks.size() - 2].kind == TK::BACKSLASH ||
           toks[toks.size() - 2].kind == TK::ARRAY || toks[toks.size() - 2].kind == TK::HASH))) {
        toks.back().text = std::string(1, src_[pos_]);
        pos_++;
        continue;
    }
    /* D299f: $| as one token, so `$|=1` is not `$` followed by `|=` */
    if (c == '$' && pos_ < src_.size() && src_[pos_] == '|') {
      pos_++;
      toks.back().text = "|";
      continue;
    }
    /* D365: $" (input field separator) as one token, so `$" = "/"` is not
       `$` followed by a string (CPAN::Distribution's `local($") = "/"`). */
    if (c == '$' && pos_ < src_.size() && src_[pos_] == '"') {
      pos_++;
      toks.back().text = "\"";
      continue;
    }
             /* ${^NAME} special lexical "control" scalar (encoding.pm's
                ${^ENCODING}, ${^E_NCODING}, ${^GLOBAL_PERIOD}). Multi-char
                caret-form control vars must use the brace form because
                $^ENCODING would read as $^E followed by NCODING. Encode as a
                single SCALAR token holding "^NAME" (dots kept, as in
                ${^GLOBAL_PERIOD}) so the parser's existing $^X scalar path
                handles it uniformly. */
             if (c == '$' && pos_ < src_.size() && src_[pos_] == '{'
                     && pos_ + 1 < src_.size() && src_[pos_ + 1] == '^') {
                 pos_++;    /* skip '{' */
                 pos_++;    /* skip the '^' */
                 std::string special = "^";
                 while (pos_ < src_.size() && src_[pos_] != '}') {
                     char ch = src_[pos_];
                     if (isalnum((unsigned char)ch) || ch == '_' || ch == '.') {
                         special += ch;
                     } else {
                         break;
                     }
                     pos_++;
                 }
                 if (pos_ < src_.size() && src_[pos_] == '}') pos_++; /* skip } */
                 toks.back().text = special;
                 continue;
             }
             /* $^X control variables: encode as "^X" in the SCALAR token text */
            if (c == '$' && pos_ < src_.size() && src_[pos_] == '^'
                    && pos_+1 < src_.size() && isupper((unsigned char)src_[pos_+1])) {
                char ctrl = src_[pos_+1];
                pos_ += 2;
                toks.back().text = std::string("^") + ctrl;
                continue;
            }
            /* $/ — force SLASH (not regex) immediately after $ sigil */
            if (c == '$' && pos_ < src_.size() && src_[pos_] == '/') {
                pos_++;
                toks.push_back({TK::SLASH, "/", line_});
            }
            continue;
        }
        if (c == '%') {
            /* heuristic: % is modulo if previous token ends an expression */
            bool afterValue = !toks.empty() && [&]{
                switch (toks.back().kind) {
                    case TK::INT: case TK::FLOAT: case TK::STRING:
                    case TK::RPAREN: case TK::RBRACKET:
                    case TK::PLUS_PLUS: case TK::MINUS_MINUS:
                        return true;
                    case TK::RBRACE: return rbraceEndsValue(toks, toks.size() - 1);   /* D299: $h{a} % 3 */
                    case TK::IDENT: {
                        /* `tied %h` takes a hash */
                        if (toks.back().text == "tied") return false;
                        /* D321: a sigil-prefixed variable name is ALWAYS a
                           value before `%`: `$n % LINELENGTH`,
                           `$i % scalar(@arr)`. `$name` lexes as SCALAR+IDENT
                           (two tokens), so the token before the name IDENT is
                           the sigil. D320's first attempt keyed only on the
                           RIGHT side ("IDENT % identifier-start -> hash") and
                           turned these into HASH sigils mid-expression,
                           breaking d71_modulo_negative.pl:104 and fasta.pl:57. */
                        if (toks.size() >= 2 &&
                            (toks[toks.size() - 2].kind == TK::SCALAR ||
                             toks[toks.size() - 2].kind == TK::ARRAY))
                            return true;
                        /* D321: a STANDALONE bareword followed by `%` +
                           identifier-start (space skipped) is a hash sigil —
                           real perl flattens the hash into the call:
                           `fieldhash %dyn_methods` (Mojo::DynamicMethods),
                           `f %h`, `f % h`. Verified vs perl 5.44: both space
                           forms flatten; `PI % 2` / `f() % 2` / `$n % X` stay
                           modulo (right side not identifier-start, or left
                           side a value). Accepted divergence: `CONST % CONST`
                           — perl inlines `use constant` values via the symbol
                           table and says modulo; a lexer-only rule must say
                           HASH (docs/mojolicious_app_handoff.md §11.3). */
                        size_t q = pos_ + 1;               /* char after '%' */
                        while (q < src_.size() && (src_[q] == ' ' || src_[q] == '\t')) q++;
                        char n = (q < src_.size()) ? src_[q] : 0;
                        /* D361: `%{` is a hash deref, never a modulo — `{`
                           cannot be a modulo operand, so a parenless bareword
                           call flattening a deref'd hash (`f %{$h}`, the
                           Autom4te/Channels.pm `_merge_options
                           %{$channels{$name}}, %opts` shape) is unambiguously
                           a hash sigil. Without this the identifier-start test
                           below reads `{` as "not identifier-start" and says
                           modulo, so the bareword auto-quotes and the call is
                           never built. (`%$` is deliberately NOT added here:
                           `$v` is a valid modulo operand, so routing `%$` to
                           HASH would regress `CONST % $v`.) */
                        if (n == '{') return false;
                        return !(isalpha((unsigned char)n) || n == '_' ||
                                 (unsigned char)n >= 0x80);
                    }
                    default: return false;
                }
            }();
            if (afterValue) {
                pos_++;
                if (peek() == '=') { pos_++; toks.push_back({TK::PERCENT_ASSIGN, "%=", line_}); }
                else toks.push_back({TK::PERCENT, "%", line_});
            } else {
                pos_++;
                toks.push_back({TK::HASH, "%", line_});
                if (tryReadMainColonIdent()) continue; /* D121: %::hash */
            }
            continue;
        }

        /* '/' is division after a value, regex otherwise */
        if (c == '/') {
            bool afterValue = !toks.empty() && [&]{
                switch (toks.back().kind) {
                    case TK::INT: case TK::FLOAT: case TK::STRING: case TK::REGEX:
                    case TK::IDENT: case TK::RPAREN: case TK::RBRACKET:
                    case TK::RBRACE:   /* } // default — hash/block result */
                    case TK::KW_UNDEF: /* undef // default */
                    case TK::KW_SHIFT: case TK::KW_POP: /* shift // 0, pop // 0
                        real Perl treats `//` after a bareword value like shift/pop as
                        defined-or (deparse: `shift @ARGV // 0`), not a regex bind — a
                        bare `/.../` after shift is division too. */
                    case TK::READLINE: /* <$fh> // '' — readline result is a value,
                        so `//` after it is defined-or, not an empty regex bind. */
                    case TK::PLUS_PLUS: case TK::MINUS_MINUS:
                        return true;
                    default: break;
                }
                /* A keyword used as a METHOD NAME — `$obj->not // []` — is a
                   value (the method's result), so a following `//` is
                   defined-or, not an empty-regex bind. The token before the
                   method name is `->`. (Mojo::UserAgent::Proxy's
                   `@{$_[0]->not // []}`: `not` lexes as KW_NOT, which is not
                   in the value list above, so `//` lexed as a regex and the
                   deref's `}` was never matched.) This does NOT touch a bare
                   `not /re/` (no `->` before `not`), which stays a regex. */
                if (toks.size() >= 2 && toks[toks.size() - 2].kind == TK::ARROW)
                    return true;
                return false;
            }();
            pos_++; /* consume '/' */
            if (afterValue) {
                if (peek() == '/') {
                    pos_++;
                    if (peek() == '=') { pos_++; toks.push_back({TK::DEFINED_OR_ASSIGN, "//=", line_}); }
                    else toks.push_back({TK::DEFINED_OR, "//", line_});
                }
                else if (peek() == '=') { pos_++; toks.push_back({TK::SLASH_ASSIGN, "/=", line_}); }
                else toks.push_back({TK::SLASH, "/", line_});
            } else {
                toks.push_back(readRegex());
            }
            continue;
        }

        pos_++; /* consume c */

        switch (c) {
            case '(':  toks.push_back({TK::LPAREN,   "(", line_}); break;
            case ')':  toks.push_back({TK::RPAREN,   ")", line_}); break;
            case '{':  toks.push_back({TK::LBRACE,   "{", line_}); break;
            case '}':  toks.push_back({TK::RBRACE,   "}", line_}); break;
            case '[':  toks.push_back({TK::LBRACKET, "[", line_}); break;
            case ']':  toks.push_back({TK::RBRACKET, "]", line_}); break;
            case ';':  toks.push_back({TK::SEMI,     ";", line_}); break;
            case ',':  toks.push_back({TK::COMMA,    ",", line_}); break;
            case '\\': toks.push_back({TK::BACKSLASH,"\\",line_}); break;
            case '?':  toks.push_back({TK::QUESTION, "?", line_}); break;
            case ':':
                /* D195: `::NAME` is main::NAME (zipdetails' `::ZIP_LOCAL_HDR_SIG`
                   and `\&::LocalHeader`). A single `:` stays the ternary/label
                   colon. pos_ is already past the first colon. */
                if (peek() == ':' && pos_ + 1 < src_.size() &&
                    (isalpha((unsigned char)src_[pos_ + 1]) || src_[pos_ + 1] == '_')) {
                    pos_++; /* second colon */
                    std::string name = "main::";
                    while (pos_ < src_.size() &&
                           (isalnum((unsigned char)src_[pos_]) || src_[pos_] == '_'))
                        name += src_[pos_++];
                    while (pos_ + 1 < src_.size() && src_[pos_] == ':' && src_[pos_ + 1] == ':') {
                        pos_ += 2;
                        name += "::";
                        while (pos_ < src_.size() &&
                               (isalnum((unsigned char)src_[pos_]) || src_[pos_] == '_'))
                            name += src_[pos_++];
                    }
                    toks.push_back({TK::IDENT, name, line_});
                    break;
                }
                toks.push_back({TK::COLON, ":", line_});
                break;
            case '+':
                if (peek() == '+') { pos_++; toks.push_back({TK::PLUS_PLUS, "++", line_}); }
                else if (peek() == '=') { pos_++; toks.push_back({TK::PLUS_ASSIGN, "+=", line_}); }
                else toks.push_back({TK::PLUS, "+", line_});
                break;
            case '-':
                if (peek() == '-') { pos_++; toks.push_back({TK::MINUS_MINUS, "--", line_}); }
                else if (peek() == '=') { pos_++; toks.push_back({TK::MINUS_ASSIGN, "-=", line_}); }
                else if (peek() == '>') { pos_++; toks.push_back({TK::ARROW, "->", line_}); }
                else {
                    /* file test: -e/-f/-d/-r/-w/-x/-z/-s/-l/-p only at expression start */
                    static const std::string ftOps = "efdrzswxoltpSTMABCbcugkROWX";   /* #11 */
                    bool afterVal = !toks.empty() && [&]{
                        switch (toks.back().kind) {
                            case TK::INT: case TK::FLOAT: case TK::STRING:
                            case TK::IDENT: case TK::RPAREN: case TK::RBRACKET:
                            case TK::PLUS_PLUS: case TK::MINUS_MINUS: return true;
                            default: return false;
                        }
                    }();
                    char nxt = peek();
                    if (!afterVal && isalpha(nxt) && ftOps.find(nxt) != std::string::npos
                            && (pos_ + 1 >= src_.size() || (!isalnum(src_[pos_+1]) && src_[pos_+1] != '_'))) {
                        pos_++;
                        toks.push_back({TK::FILETEST, std::string(1, nxt), line_});
                    } else {
                        toks.push_back({TK::MINUS, "-", line_});
                    }
                }
                break;
            case '*':
                if (peek() == '*') {
                    pos_++;
                    if (peek() == '=') { pos_++; toks.push_back({TK::POW_ASSIGN, "**=", line_}); }
                    else toks.push_back({TK::STAR_STAR, "**", line_});
                }
                else if (peek() == '=') { pos_++; toks.push_back({TK::STAR_ASSIGN, "*=", line_}); }
                else toks.push_back({TK::STAR, "*", line_});
                break;
            case '%':
                toks.push_back({TK::PERCENT, "%", line_}); break;
            case '.':
                if (peek() == '.') { pos_++; toks.push_back({TK::DOTDOT, "..", line_}); }
                else if (peek() == '=') { pos_++; toks.push_back({TK::DOT_ASSIGN, ".=", line_}); }
                else if (isdigit((unsigned char)peek())) {
                    /* A leading-dot number (.5, .2) is a term. After a
                       value (`1 .5`, `time.5`, `f.5`) the dot stays
                       concatenation and the digits are the next term.
                       Comma, operators, and `return`/`print` expect a
                       term, which is the Term::Cap pad-table shape. */
                    bool expectTerm = toks.empty();
                    if (!expectTerm) {
                        switch (toks.back().kind) {
                            case TK::SEMI: case TK::COMMA:
                            case TK::LPAREN: case TK::LBRACE: case TK::LBRACKET:
                            case TK::FATARROW: case TK::COLON:
                            case TK::PLUS: case TK::MINUS: case TK::STAR:
                            case TK::SLASH: case TK::PERCENT: case TK::STAR_STAR:
                            case TK::EQ: case TK::NE: case TK::LT: case TK::GT:
                            case TK::LE: case TK::GE:
                            case TK::STR_EQ: case TK::STR_NE: case TK::STR_LT:
                            case TK::STR_GT: case TK::STR_LE: case TK::STR_GE:
                            case TK::AND: case TK::OR: case TK::NOT:
                            case TK::AND2: case TK::OR2: case TK::DEFINED_OR:
                            case TK::TILDE: case TK::CARET:
                            case TK::LSHIFT: case TK::RSHIFT:
                            case TK::ASSIGN:
                            case TK::PLUS_ASSIGN: case TK::MINUS_ASSIGN:
                            case TK::STAR_ASSIGN: case TK::SLASH_ASSIGN:
                            case TK::DOT_ASSIGN: case TK::PERCENT_ASSIGN:
                            case TK::POW_ASSIGN: case TK::OR_ASSIGN:
                            case TK::AND_ASSIGN: case TK::DEFINED_OR_ASSIGN:
                            case TK::X_ASSIGN: case TK::BITAND_ASSIGN:
                            case TK::BITOR_ASSIGN: case TK::BITXOR_ASSIGN:
                            case TK::LSHIFT_ASSIGN: case TK::RSHIFT_ASSIGN:
                            case TK::QUESTION: case TK::BACKSLASH:
                            case TK::KW_RETURN: case TK::KW_PRINT:
                            case TK::KW_SAY: case TK::KW_PRINTF:
                            case TK::KW_SPRINTF: case TK::KW_DIE:
                            case TK::KW_WARN: case TK::KW_NOT:
                            case TK::KW_AND: case TK::KW_OR:
                            case TK::KW_IF: case TK::KW_ELSIF:
                            case TK::KW_UNLESS: case TK::KW_WHILE:
                            case TK::KW_UNTIL: case TK::KW_FOR:
                            case TK::KW_FOREACH:
                                expectTerm = true;
                                break;
                            default:
                                break;
                        }
                    }
                    if (expectTerm) {
                        std::string num = ".";
                        while (isdigit((unsigned char)peek()) || peek() == '_') {
                            num += peek();
                            pos_++;
                        }
                        if (peek() == 'e' || peek() == 'E') {
                            num += peek();
                            pos_++;
                            if (peek() == '+' || peek() == '-') {
                                num += peek();
                                pos_++;
                            }
                            while (isdigit((unsigned char)peek())) {
                                num += peek();
                                pos_++;
                            }
                        }
                        std::string clean;
                        for (char ch : num) if (ch != '_') clean += ch;
                        toks.push_back({TK::FLOAT, clean, line_});
                        break;
                    }
                    toks.push_back({TK::DOT, ".", line_});
                }
                else toks.push_back({TK::DOT, ".", line_});
                break;
            case '=':
                if (peek() == '=') { pos_++; toks.push_back({TK::EQ, "==", line_}); }
                else if (peek() == '>') { pos_++; toks.push_back({TK::FATARROW, "=>", line_}); }
                else if (peek() == '~') { pos_++; toks.push_back({TK::BIND, "=~", line_}); }
                else toks.push_back({TK::ASSIGN, "=", line_});
                break;
            case '!':
                if (peek() == '=') { pos_++; toks.push_back({TK::NE, "!=", line_}); }
                else if (peek() == '~') { pos_++; toks.push_back({TK::NBIND, "!~", line_}); }
                else toks.push_back({TK::NOT, "!", line_});
                break;
            case '<': {
                if (peek() == '<') {
                    pos_++; /* consume second < */
                    Token t = readHeredoc();
                    if (t.kind != TK::EOF_TOK) { toks.push_back(t); break; }
                    /* not a heredoc — emit shift operator */
                    if (peek() == '=') { pos_++; toks.push_back({TK::LSHIFT_ASSIGN, "<<=", line_}); }
                    else toks.push_back({TK::LSHIFT, "<<", line_});
                    break;
                }
                if (peek() == '=' && pos_ + 1 < src_.size() && src_[pos_ + 1] == '>') {
                    pos_ += 2; toks.push_back({TK::SPACESHIP, "<=>", line_}); break;
                }
                if (peek() == '=') { pos_++; toks.push_back({TK::LE, "<=", line_}); break; }
                /* readline: <$ident>, <STDIN>, <STDERR>, <STDOUT>, <> */
                {
                    size_t save = pos_;
                    std::string rl;
                    if (pos_ < src_.size() && src_[pos_] == '$') { pos_++; }
                    while (pos_ < src_.size() && (isalnum((unsigned char)src_[pos_]) || src_[pos_] == '_'))
                        rl += src_[pos_++];
                    if (pos_ < src_.size() && src_[pos_] == '>') {
                        pos_++;  /* consume '>' */
                        toks.push_back({TK::READLINE, rl, line_});
                        break;
                    }
                    pos_ = save;
                }
                /* D164: diamond-glob <PATTERN> — real Perl treats <...>
                   as glob(...) whenever its contents aren't a bare
                   filehandle-shaped token (pure identifier, optionally
                   `$`-prefixed) — e.g. <*.c>, <path/*.txt>, <~/.bashrc>.
                   Single-line only (bail to plain '<' on newline/EOF),
                   matching real Perl. Emits the same TK::READLINE token
                   the identifier case uses; codegen's case NK::Readline
                   distinguishes a glob pattern from a filehandle name by
                   checking whether the text is a pure identifier. Note:
                   the pattern text is NOT variable-interpolated (unlike
                   real Perl's <$dir/*.txt> form) — scoped out; a literal
                   pattern (the common real-world shape) works.

                   Only attempted where a *term* is expected, not after a
                   value — a genuine less-than ($a < $b, foo() < 5, ...)
                   always has a value token immediately before '<', so
                   this guard is both necessary and sufficient to avoid
                   misparsing `$a < $b > $c`-shaped comparisons as a
                   diamond-glob scan swallowing everything up to the
                   first unrelated later '>' on the same line. */
                bool ltAfterVal = !toks.empty() && [&]{
                    switch (toks.back().kind) {
                        case TK::INT: case TK::FLOAT: case TK::STRING:
                        case TK::IDENT: case TK::RPAREN: case TK::RBRACKET:
                        case TK::PLUS_PLUS: case TK::MINUS_MINUS:
                            return true;
                        default: return false;
                    }
                }();
                if (!ltAfterVal) {
                    /* Extra safety belt beyond ltAfterVal: only scan
                       through characters that plausibly belong in a
                       filename/glob pattern. Any other character (a
                       space, &&, =, etc.) aborts the scan immediately
                       rather than continuing to hunt for a '>' — this
                       keeps something like `$h{k} < 5 && $x > 2`
                       (where RBRACE isn't in the afterVal set above)
                       from being swallowed as a bogus glob pattern. */
                    size_t save = pos_;
                    std::string rl;
                    static const std::string globSafeChars =
                        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
                        "0123456789_./\\-*?[]~@:+,$\"'{}";
                    while (pos_ < src_.size() && src_[pos_] != '>' &&
                           globSafeChars.find(src_[pos_]) != std::string::npos)
                        rl += src_[pos_++];
                    if (!rl.empty() && pos_ < src_.size() && src_[pos_] == '>') {
                        pos_++;  /* consume '>' */
                        toks.push_back({TK::READLINE, rl, line_});
                        break;
                    }
                    pos_ = save;
                }
                toks.push_back({TK::LT, "<", line_});
                break;
            }
            case '>':
                if (peek() == '>') {
                    pos_++;
                    if (peek() == '=') { pos_++; toks.push_back({TK::RSHIFT_ASSIGN, ">>=", line_}); }
                    else toks.push_back({TK::RSHIFT, ">>", line_});
                }
                else if (peek() == '=') { pos_++; toks.push_back({TK::GE, ">=", line_}); }
                else toks.push_back({TK::GT, ">", line_});
                break;
            case '&':
                if (peek() == '&') {
                    pos_++;
                    if (peek() == '=') { pos_++; toks.push_back({TK::AND_ASSIGN, "&&=", line_}); }
                    else toks.push_back({TK::AND2, "&&", line_});
                }
                else if (peek() == '=') { pos_++; toks.push_back({TK::BITAND_ASSIGN, "&=", line_}); }
                else toks.push_back({TK::AND, "&", line_});
                break;
            case '|':
                if (peek() == '|') {
                    pos_++;
                    if (peek() == '=') { pos_++; toks.push_back({TK::OR_ASSIGN, "||=", line_}); }
                    else toks.push_back({TK::OR2, "||", line_});
                }
                else if (peek() == '=') { pos_++; toks.push_back({TK::BITOR_ASSIGN, "|=", line_}); }
                else toks.push_back({TK::OR, "|", line_});
                break;
            case '^':
                if (peek() == '=') { pos_++; toks.push_back({TK::BITXOR_ASSIGN, "^=", line_}); }
                else toks.push_back({TK::CARET, "^", line_});
                break;
            case '~':
                toks.push_back({TK::TILDE, "~", line_});
                break;
            default:
                /* skip unknown */
                break;
        }
    }

    /* handle string-comparison operators that look like barewords */
    /* (eq ne lt gt le ge) — already handled as IDENT; parser must promote */

    toks.push_back({TK::EOF_TOK, "", line_});
    stampFile(toks);
    return toks;
}
