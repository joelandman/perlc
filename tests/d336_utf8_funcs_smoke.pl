# D336: utf8::downgrade / utf8::upgrade / utf8::is_utf8 native dispatch.
# Real perl's utf8 pragmas are XS; perlc implements the three Mojo uses
# natively. is_utf8 tests the internal UTF8 flag; upgrade turns it on
# WITHOUT touching the bytes (perl's upgrade does neither) and returns the
# UTF-8 length; downgrade converts a genuine flagged string to Latin-1 and
# DIES on a character > 0xFF ("Wide character in subroutine entry"), while
# a MALFORMED sequence (including an upgraded raw-byte string like
# "se\xf1or") just clears the flag and keeps the bytes, as perl does.
use strict; use warnings;

my $s = "caf\xe9";                       # Latin-1 bytes, flag off
print "1 is_utf8=", (utf8::is_utf8($s) ? 1 : 0), "\n";

my $n1 = utf8::upgrade($s);
print "2 up-len=$n1 is_utf8=", (utf8::is_utf8($s) ? 1 : 0), "\n";

# a genuine wide character (chr > 0xFF): flagged, and downgrade dies
my $w = chr(0x100);
print "3 wide-is_utf8=", (utf8::is_utf8($w) ? 1 : 0), "\n";
my $ok = eval { utf8::downgrade($w); 1 };
print "4 wide-downgrade=", ($ok ? "ok" : "died"), "\n";

# upgrade of plain ASCII: flag on, length unchanged
my $n2 = utf8::upgrade("plain");
print "5 ascii-up-len=$n2\n";

# is_utf8 of a plain string literal is false
print "6 literal-is_utf8=", (utf8::is_utf8("abc") ? 1 : 0), "\n";

# downgrade of an unflagged string is a no-op success
my $u = "bytes";
my $r = utf8::downgrade($u);
print "7 unflagged-down=", ($r ? 1 : 0), " is_utf8=", (utf8::is_utf8($u) ? 1 : 0), "\n";

# an upgraded raw-byte string with a MALFORMED sequence (lone 0xF1):
# perl does not die — it clears the flag and keeps the bytes
my $m = "se\xf1or";
utf8::upgrade($m);
my $rm = eval { utf8::downgrade($m); 1 };
print "8 malformed-down=", ($rm ? "ok" : "died"), " is_utf8=", (utf8::is_utf8($m) ? 1 : 0), "\n";