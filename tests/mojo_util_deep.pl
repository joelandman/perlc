use Mojo::Util qw(
    trim unindent quote unquote
    camelize decamelize slugify
    xml_escape url_escape url_unescape
    humanize_bytes secure_compare
    b64_encode b64_decode
    sha1_sum md5_sum hmac_sha1_sum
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
