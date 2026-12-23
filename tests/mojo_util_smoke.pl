use Mojo::Util qw(trim camelize decamelize slugify sha1_sum punycode_encode punycode_decode gzip gunzip encode decode);

# trim
print "trim<[", trim("\t foo bar \n"), "]\n";

# camelize
print "cam<[", camelize("foo_bar_baz"), "]\n";

# decamelize (class-ish)
print "dec<[", decamelize("FooBar::Baz"), "]\n";

# slugify
print "slug<[", slugify("Joel is a slug!!"), "]\n";

# sha1 (alias) - digest of "foo"
print "sha1<[", sha1_sum("foo"), "]\n";

# ---- punycode ----
# encode is always ASCII output (punycode), safe to print directly
print "pe<[", punycode_encode("hello"), "]\n";
# decode producing Latin-1-only output (all code points <= 255)
print "pd<[", punycode_decode("bcher-kva"), "]\n";

# ---- gzip / gunzip ----
# zero the mtime (bytes 4-7) so the revealed bytes compare deterministically.
my $z = gzip("the quick brown fox");
my @b = split //, $z;
$b[4] = $b[5] = $b[6] = $b[7] = "\x00";
print "gz<[", join(",", map { ord $_ } @b), "]\n";
print "gzrt<", (gunzip($z) eq "the quick brown fox" ? "ok" : "FAIL"), "]\n";

# ---- encode / decode ----
my $e = encode("UTF-8", "caf\x{e}");
my $d = decode("UTF-8", $e);
print "enc<[", ($d eq "caf\x{e}" ? "ok" : "FAIL"), "]\n";
print "enclen=", length($e), "\n";

# ---- html_unescape (smoke) ----
sub cps { return join(",", map { ord $_ } split //, $_[0]); }
# &amp; -> & ; a non-wide result prints directly.
print "hun<[", html_unescape("a &amp; b"), "]\n";
print "hun=", cps(html_unescape("&#128;")), "\n";   # C1 remap -> U+20AC (wide)
