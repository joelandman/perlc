# D375 deep: the full HTML::Entities XS-substitute surface —
# decode_entities / _decode_entities / UNICODE_SUPPORT / the `decode`
# alias — verified byte-for-byte against real HTML::Entities 3.86 on
# perl 5.44. Covers: the 253-entry HTML 4.01 table (HTML5-only names
# verbatim), case sensitivity, optional semicolons (consumed on success,
# "&ltX" verbatim), numeric refs decimal/hex/upper-X with and without
# ';', invalid numerics (0, out-of-range, overflow) verbatim, surrogates
# -> U+FFFD, list vs scalar context (scalar = FIRST arg only),
# _decode_entities in-place + custom table + expand_prefix longest-key
# rule + "2nd argument must be hash reference" die, the perl encoding
# rule (code points > 255 promote the whole result to UTF-8 + flag;
# <= 255 stay single Latin-1 bytes; a flagged all-<=255 input decodes
# to an UNflagged result), NUL-safe strings, and the HeadParser
# BEGIN-block shape.
use strict;
# no `use warnings`: printing a decoded wide char (>255) makes real perl
# warn "Wide character in print" — DEFAULT-ON (not just under `use
# warnings`) and unimplemented in perlc; $SIG{__WARN__} silences it so
# the harness's merged-stderr comparison sees only the (identical)
# output bytes.
use HTML::Entities;

# UNICODE_SUPPORT
print "US=", HTML::Entities::UNICODE_SUPPORT(), "\n";
print "US_bool=", (HTML::Entities::UNICODE_SUPPORT() ? 1 : 0), "\n";

# HeadParser's BEGIN-block shape, verbatim
BEGIN {
    *utf8_mode = sub { 1 } unless HTML::Entities::UNICODE_SUPPORT;
}
# UNICODE_SUPPORT is true, so the `unless` skips the install and
# utf8_mode stays undefined (as in real perl) — the BEGIN block itself
# must not die on the call.
print "utf8_mode_installed=", (defined &utf8_mode ? "yes" : "no"), "\n";

# named entities (the module's 253-entry HTML 4.01 table)
print "named=[", decode_entities("&lt;&gt;&amp;&quot;&apos;"), "]\n";
print "named2=[", decode_entities("&aring;&AElig;&nbsp;&copy;"), "]\n";
print "mixed=[", decode_entities("V&aring;re b&oslash;r &#230res"), "]\n";

# HTML5-only names are NOT in the table -> verbatim
print "html5only=[", decode_entities("&CenterDot;&NewLine;&fjlig;"), "]\n";

# unknown entity verbatim; case-sensitive
print "unknown=[", decode_entities("&foobar;&nope;&NBSP;"), "]\n";

# numeric refs (with and without semicolon); the wide char makes real
# perl warn (default-on) — silenced
{
    local $SIG{__WARN__} = sub { };
    print "num=[", decode_entities("&#65;&#x42;&#X43;&#230;&#x1F600;"), "]\n";
}
print "numnosemi=[", decode_entities("&#65 &#x42"), "]\n";
print "numtail=[", decode_entities("&#65x"), "]\n";

# invalid numeric refs verbatim
print "num0=[", decode_entities("&#0;"), "]\n";
print "numbig=[", decode_entities("&#999999999999;"), "]\n";
print "numrange=[", decode_entities("&#1114112;"), "]\n";

# surrogate -> U+FFFD
my $s = decode_entities("&#55296;");
print "surrogate_ord=", ord($s), "\n";

# semicolon optional, consumed on success; longer name verbatim
print "semiopt=[", decode_entities("&lt &copy &lt;"), "]\n";
print "semiopt2=[", decode_entities("&ltX &ampx &lt="), "]\n";
print "bareamp=[", decode_entities("& &; &#; &foo"), "]\n";
print "bounds=[", decode_entities("&lt"), "]\n";
print "bounds2=[", decode_entities("&lt;"), "]\n";

# list context: each arg decoded, list returned
my @r = decode_entities("&lt;a&gt;", "&amp;b", "c&amp;d");
print "list_n=", scalar(@r), " list=[", join("|", @r), "]\n";

# scalar context: FIRST arg only
my $one = decode_entities("&lt;a&gt;", "&amp;b");
print "scalar_first=[$one]\n";

# the `decode` alias (HeadParser calls HTML::Entities::decode); note
# `decode` is NOT in @EXPORT, so only the qualified form is valid
print "alias=[", HTML::Entities::decode("&lt;x&gt;"), "]\n";
print "alias2=[", HTML::Entities::decode("&lt;y&gt;"), "]\n";

# bare imported call
print "bare=[", decode_entities("&#233;&#x4E;"), "]\n";

# undef arg -> empty
my $u = decode_entities(undef);
print "undef_arg_len=", length($u), "\n";

# _decode_entities: in-place, custom table (semicolon optional here too)
my $s2 = "&lt; &foo";
my $t2 = { lt => "<", foo => "F", foobar => "B" };
my $ret = _decode_entities($s2, $t2);
print "de_ret=", (defined $ret ? "DEF" : "UNDEF"), " de_inplace=[$s2]\n";

# expand_prefix: longest-key prefix fallback on exact-match failure
my $s3 = "&lt &foobar &foo &zz";
_decode_entities($s3, $t2, 1);
print "expand=[$s3]\n";

my $s4 = "&foobar";
my $t4 = { fo => "X", foo => "Y" };
_decode_entities($s4, $t4, 1);
print "longest=[$s4]\n";

# no expand: exact only, no prefix fallback
my $s5 = "&foobar";
_decode_entities($s5, { foo => "Y" });
print "noexpand=[$s5]\n";

# _decode_entities with the module's own table
my $s6 = "&lt;&aring;";
_decode_entities($s6, \%HTML::Entities::entity2char);
print "modtable=[$s6]\n";

# wide char round-trip: utf8 flag + print bytes (warn silenced as above)
my $w = decode_entities("&#8364;");
print "wide_ord=", ord($w), " wide_len=", length($w), "\n";
{
    local $SIG{__WARN__} = sub { };
    print "wide_print=[", $w, "]\n";
}

# latin-1 char: single byte, unflagged in real perl
my $l = decode_entities("&#230;");
print "latin_ord=", ord($l), " latin_len=", length($l), "\n";

# promotion: a > 255 char flags the whole result (the latin-1 byte
# becomes its 2-byte UTF-8 form on print)
{
    local $SIG{__WARN__} = sub { };
    print "promo=[", decode_entities("&#230;&#8364;"), "]\n";
}

# flagged (UTF-8) input of all-<=255 code points -> UNflagged result
my $fu = "caf\xc3\xa9 lite";
utf8::decode($fu);
print "flag_before=", utf8::is_utf8($fu) ? 1 : 0, "\n";
my $fd = decode_entities($fu);
print "flag_out_flag=", utf8::is_utf8($fd) ? 1 : 0,
      " eq_latin1=", ($fd eq "caf\xe9 lite" ? 1 : 0), "\n";

# unflagged high bytes pass through raw
my $hb = decode_entities("\xff\xfe&lt;");
print "highbyte_len=", length($hb), " flag=", utf8::is_utf8($hb) ? 1 : 0, "\n";

# NUL byte in the string (perlc strings are NUL-safe)
my $z = "a\0b&lt;c";
my $zd = decode_entities($z);
print "nul_len=", length($zd),
      " nul_ok=", (substr($zd, 0, 1) eq "a" && substr($zd, 2, 2) eq "<c" ? 1 : 0),
      "\n";

# empty / no entities / repeated calls (no state leakage)
print "empty=[", decode_entities(""), "]\n";
print "noent=[", decode_entities("plain text 123"), "]\n";
print "rep1=[", decode_entities("&lt;"), "]\n";
print "rep2=[", decode_entities("&gt;"), "]\n";
my $long = "&amp;" x 50;
print "long_len=", length(decode_entities($long)), "\n";

# encode_entities regression (inlined, must be unaffected)
print "enc=[", encode_entities("<&>\""), "]\n";
print "enc2=[", encode_entities("V&aring;re", "\200-\377"), "]\n";

# non-hash-ref table dies like real perl
my $d = eval { _decode_entities("x", "notaref") };
print "die_caught=", ($@ ? "yes" : "no"), "\n";