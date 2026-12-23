use Mojo::Util qw(
    trim unindent quote unquote
    camelize decamelize slugify
    xml_escape url_escape url_unescape
    humanize_bytes secure_compare
    b64_encode b64_decode
    sha1_sum md5_sum hmac_sha1_sum
    punycode_encode punycode_decode
    html_unescape html_attr_unescape
);

# ---- trim ----
print "t1<[", trim("  hello world  "), "]\n";
print "t2<[", trim("\t\n  spaced  \n\t"), "]\n";
print "t3<[", trim(""), "]\n";
print "t4<[", trim("nospace"), "]\n";

# ---- unindent ----
print "u1<[", unindent("    line1\n    line2\n"), "]\n";
print "u2<[", unindent("  a\n  b\n    c\n"), "]\n";
print "u3<[", unindent("already\nflush\n"), "]\n";

# ---- quote / unquote round trip ----
for my $s ("hello", 'has"quote', 'has\\back', 'plain', '') {
    my $q = quote($s);
    my $r = unquote($q);
    print "q1<", ($r eq $s ? "ok" : "FAIL"), ">$s\n";
}
print "q2<[", quote("a\"b"), "]\n";
print "u2<[", unquote("\"a\\\"b\""), "]\n";

# ---- camelize ----
print "c1<[", camelize("foo_bar"), "]\n";
print "c2<[", camelize("foo_bar_baz"), "]\n";
print "c3<[", camelize("already"), "]\n";

# ---- decamelize ----
print "d1<[", decamelize("FooBar"), "]\n";
print "d2<[", decamelize("FooBar::Baz"), "]\n";
print "d3<[", decamelize("ABCDef"), "]\n";
print "d4<[", decamelize("lowercase"), "]\n";
print "d5<[", decamelize("mainClass::subMethod"), "]\n";

# ---- slugify ----
print "s1<[", slugify("Joel is a slug"), "]\n";
print "s2<[", slugify("This is: a test? YES!"), "]\n";
print "s3<[", slugify("  leading and trailing  "), "]\n";

# ---- xml_escape ----
print "x1<[", xml_escape("<div>&\"'"), "]\n";
print "x2<[", xml_escape("plain text"), "]\n";

# ---- url_escape / url_unescape round trip ----
my $raw = "a b/c;d=e?f#g&h=i";
my $enc = url_escape($raw);
my $dec = url_unescape($enc);
print "u1<", ($dec eq $raw ? "ok" : "FAIL"), ">$raw\n";
print "u2<[", url_escape("foo;bar"), "]\n";
print "u3<[", url_unescape("foo%3Bbar"), "]\n";

# ---- humanize_bytes ----
print "h1<[", humanize_bytes(0), "]\n";
print "h2<[", humanize_bytes(512), "]\n";
print "h3<[", humanize_bytes(1024), "]\n";
print "h4<[", humanize_bytes(1536), "]\n";
print "h5<[", humanize_bytes(-1536), "]\n";
print "h6<[", humanize_bytes(1073741824), "]\n";
print "h7<[", humanize_bytes(549755813888), "]\n";

# ---- secure_compare ----
print "s1>", secure_compare("abc", "abc"), "\n";
print "s2>", secure_compare("abc", "abd"), "\n";
print "s3>", secure_compare("abc", "abcd"), "\n";
print "s4>", secure_compare("", ""), "\n";

# ---- b64 round trip ----
my @bins = ("", "a", "ab", "abc", "abcd", "abcde", join("", map { chr($_) } 0..255));
for my $b (@bins) {
    my $e = b64_encode($b, "");
    my $d = b64_decode($e);
    print "b1<", ($d eq $b ? "ok" : "FAIL"), ">", length($b), "\n";
}
print "b2<[", b64_encode("hello", ""), "]\n";
print "b3<[", b64_decode("aGVsbG8="), "]\n";

# ---- digests ----
print "sha1<[", sha1_sum("foo"), "]\n";
print "md5<[", md5_sum("foo"), "]\n";
print "hmac<[", hmac_sha1_sum("foo", "passw0rd"), "]\n";

# ---- punycode (RFC 3492) ----
# encode output is always ASCII (punycode), safe to print directly.
print "pe1<[", punycode_encode("hello"), "]\n";
print "pe2<[", punycode_encode(""), "]\n";
print "pe3<[", punycode_encode("A"), "]\n";
print "pe4<[", punycode_encode("a"), "]\n";
print "pe5<[", punycode_encode("buchr-esa"), "]\n";
# encode wide-only (CJK via chr, no latin1 mix - perlc concat is faithful here)
my $pc_cjk = chr(0x4E2D).chr(0x6587);
print "pe6<[", punycode_encode($pc_cjk), "]\n";
my $pc_emoji = chr(0x1F600);
print "pe7<[", punycode_encode($pc_emoji), "]\n";

# decode producing Latin-1-only output (all code points <= 255): safe to print.
print "pd1<[", punycode_decode("bcher-kva"), "]\n";
print "pd2<[", punycode_decode("buchr-esa"), "]\n";
print "pd3<[", punycode_decode(""), "]\n";

# decode producing wide (CJK) output: reveal code points via ord/split.
# (perl prints these as UTF-8 with a wide-char warning that perlc does not
#  emit - a pre-existing perlc limitation - so we compare the code points.)
my $pd_cjk = punycode_decode("fiq228c");
my @pc_cjk = split //, $pd_cjk;
print "pd4=", join(",", map { ord $_ } @pc_cjk), " len=", length($pd_cjk), "\n";
my $pd_wide = punycode_decode("hello");
my @pc_wide = split //, $pd_wide;
print "pd5=", join(",", map { ord $_ } @pc_wide), "\n";

# round trips (compare via eq / ord; wide revealed without printing).
print "pd6=", (punycode_decode(punycode_encode($pc_cjk)) eq $pc_cjk ? "1" : "0"),
      " rtw=", (punycode_decode(punycode_encode("hello")) eq "hello" ? "1" : "0"), "\n";

# ---- html_unescape / html_attr_unescape ----
# Wide results are revealed by code point (split // + ord), which is identical
# for perl and perlc. Because UTF-8 is a bijection between code points and byte
# sequences, and both engines flag a string wide iff any code point > 255,
# code-point equality here implies byte-identity of the true output.
sub cps { return join(",", map { ord $_ } split //, $_[0]); }
# non-wide results (all code points <= 255) are safe to print verbatim.
print "h1<[", html_unescape("foo &amp; bar"), "]\n";   # &amp; -> &
print "h2<[", html_unescape("a&nbsp;b"), "\n";        # nbsp -> U+00A0 (160)
print "h3<[", html_unescape("&#38;"), "]\n";           # numeric dec of amp
print "h4<[", html_unescape("&amp"), "]\n";            # trailing, no ; (text accepts)
print "h5<[", html_unescape(""), "]\n";                # empty
print "h6<[", html_unescape("no entity here"), "]\n";  # plain text
print "h7<[", html_unescape("&amp;copy;"), "]\n";      # &amp; then literal copy;

# wide output via code points.
print "h8=", cps(html_unescape("&#169;")), "\n";       # U+00A9 copyright
print "h9=", cps(html_unescape("&#x169;")), "\n";      # U+0169 latin small y
print "h10=", cps(html_unescape("&#x20AC;")), "\n";    # U+20AC euro
print "h11=", cps(html_unescape("&#128;")), "\n";      # C1 remap -> U+20AC euro
print "h12=", cps(html_unescape("&#130;")), "\n";      # C1 remap -> U+201A
print "h13=", cps(html_unescape("&#xD800;")), "\n";    # surrogate -> U+FFFD
print "h14=", cps(html_unescape("&#0;")), "\n";        # zero -> U+FFFD
print "h15=", cps(html_unescape("&#x110000;")), "\n";  # > U+10FFFF -> U+FFFD
print "h16=", cps(html_unescape("&#x1FFFFF;")), "\n";  # > U+10FFFF -> U+FFFD

# partial-name (chop-from-end) semantics: longest matching prefix wins,
# the remainder is kept verbatim.
print "h17=", cps(html_unescape("&ampere;")), "\n";    # &amp + ere; -> &ere;
print "h18=", cps(html_unescape("&notanent;")), "\n";  # no match -> unchanged
print "h19=", cps(html_unescape("&unknownent")), "\n"; # no trailing ; text->kept
print "h20=", cps(html_unescape("pre&#169;post")), "\n";# embedded in text

# attr mode: a non-';' ending name is only accepted if the last chopped char
# is outside [A-Za-z0-9=] (here there is nothing chopped, so bare works),
# but &amp= keeps its '=' because '=' is disallowed and there is no ';'.
print "a1<[", html_attr_unescape("&amp;"), "]\n";      # -> &
print "a2<[", html_attr_unescape("&amp"), "]\n";       # -> & (nothing chopped)
print "a3<[", html_attr_unescape("&nbsp"), "]\n";      # -> U+00A0 (160)
print "a4<=", cps(html_attr_unescape("&amp=")), "\n";  # -> &amp= (unchanged)
print "a5<=", cps(html_attr_unescape("&amp=x")), "\n"; # -> &amp=x (unchanged)
print "a6<[", html_attr_unescape("&unknownent"), "]\n";# no match -> unchanged
print "a7=", cps(html_attr_unescape("&copy;")), "\n";  # -> U+00A9
print "a8=", cps(html_attr_unescape("xamp;y")), "\n"; # embedded -> x&y
print "a9=", cps(html_attr_unescape("&#128;")), "\n";  # C1 remap in attr too

# round trips / symmetry checks.
print "h10r=", (html_unescape("&#38;") eq "&" ? "1" : "0"), "\n";
print "h11r=", (html_unescape("&#x169;") eq chr(0x0169) ? "1" : "0"), "\n";
print "a10r=", (html_attr_unescape("&amp;") eq "&" ? "1" : "0"), "\n";

# ---- gzip / gunzip (zlib raw deflate, RFC 1952) ----
# gzip stamps an mtime in bytes 4-7 (current wall-clock time), which is
# nondeterministic across runs exactly as in perl; zero it before revealing
# bytes so the perl-vs-perlc comparison is stable.
sub gz_hex {
    my $z = shift;
    substr($z, 4, 4) = "\x00\x00\x00\x00";
    return join(",", map { ord $_ } split //, $z);
}
my @gz_in = (
    "Hello, World! " x 20,
    "",
    ("X" x 3000),
    join("", map { chr($_) } 0..255),
    ("the quick brown fox jumps over the lazy dog. " x 30),
);
for my $in (@gz_in) {
    my $z  = gzip($in);
    my $d  = gunzip($z);
    print "gz1<", ($d eq $in ? "ok" : "FAIL"),
          " in=", length($in), " out=", length($d), ">\n";
    print "gz2=", gz_hex($z), "\n";
}
# a gzip with a stored FNAME (FLG bit 3) must still gunzip: perlc skips the
# NUL-terminated name before inflating the deflate body.
{
    my $orig = gzip("FNAME test data");
    my $with = "\x1f\x8b\x08\x08test\x00" . substr($orig, 7);
    my $back = gunzip($with);
    print "gz3<", ($back eq "FNAME test data" ? "ok" : "FAIL"), ">\n";
}

# ---- encode / decode (UTF-8 via the Encode core) ----
# wide-only (all code points > 255); revealed via ord/split to avoid perl's
# wide-char print warning that perlc does not emit.
my $enc_utf8 = encode("UTF-8", "caf\x{e} \x{4e2d}\x{6587}");
print "enc1 len=", length($enc_utf8), " bytes=",
      join(",", map { ord $_ } split //, $enc_utf8), "\n";
my $dec_utf8 = decode("UTF-8", $enc_utf8);
print "enc2 eq=", ($dec_utf8 eq "caf\x{e} \x{4e2d}\x{6587}" ? "1" : "0"), "\n";
# ASCII fast path (flag stays off; bytes are unchanged)
my $ascii = "hello world 123";
print "enc3 eq=", (encode("UTF-8", $ascii) eq $ascii ? "1" : "0"), "\n";
print "enc4 eq=", (decode("UTF-8", $ascii) eq $ascii ? "1" : "0"), "\n";
print "enc5 bytes=", join(",", map { ord $_ } split //, encode("UTF-8", "abc")), "\n";
