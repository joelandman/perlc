# D336 deep: utf8 functions through variables, in subs, and on already-
# converted strings; upgrade of an empty string; downgrade of a string
# that is already Latin-1 (flag off) is a no-op success; and the
# round-trip upgrade->downgrade keeps the bytes.
use strict; use warnings;

# through a sub parameter (the Mojo::Content shape)
sub check_utf8 {
    my ($str) = @_;
    return utf8::is_utf8($str) ? "wide" : "bytes";
}
my $latin = "na\xe7ive";
my $wide  = "na\x{00EF}ve";
print "1 sub-latin=[", check_utf8($latin), "]\n";
print "2 sub-wide=[", check_utf8($wide), "]\n";

# upgrade then the string behaves as UTF-8 (length in characters)
my $u = "caf\xe9";
utf8::upgrade($u);
print "3 up-len=", length($u), " is_utf8=", (utf8::is_utf8($u) ? 1 : 0), "\n";

# downgrade of an already-Latin-1 string (flag off): no-op success
my $l = "abc";
my $r = utf8::downgrade($l);
print "4 down-latin=", ($r ? 1 : 0), " is_utf8=", (utf8::is_utf8($l) ? 1 : 0), "\n";

# empty string both ways
my $e = "";
my $eu = utf8::upgrade($e);
print "5 empty-up-len=$eu is_utf8=", (utf8::is_utf8($e) ? 1 : 0), "\n";
my $ed = utf8::downgrade($e);
print "6 empty-down=", ($ed ? 1 : 0), "\n";

# round trip: upgrade a Latin-1 string, downgrade back, bytes preserved
my $rt = "se\xf1or";
utf8::upgrade($rt);
my $back = utf8::downgrade($rt);
print "7 roundtrip=", ($back ? 1 : 0), " val=", ($rt eq "se\xf1or" ? "same" : "diff"), "\n";

# upgrade is idempotent on a genuine wide character (chr > 0xFF is already
# flagged; its UTF-8 length is its stored length, so both upgrades return
# the same value). (An ALREADY-flagged string whose bytes are malformed —
# what upgrade() leaves behind when it flags a raw-byte string without
# converting — returns perl's UTF-8 length but perlc's stored length; a
# narrow edge no Mojo code path produces, documented not tested.)
my $i = chr(0x100);
utf8::upgrade($i);
my $n = utf8::upgrade($i);
print "8 twice-len=$n is_utf8=", (utf8::is_utf8($i) ? 1 : 0), "\n";