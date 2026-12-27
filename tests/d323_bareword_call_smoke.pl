# D323: a DECLARED sub followed by a bareword IDENT is a bareword call:
# `wrap tag()`, `wrap tag`, `wrap tag() . "!"` all evaluate as wrap(tag()) —
# the trailing bareword is a zero-arg call (real perl 5.44 verified). D323b:
# a native module's imported function is a call too (`wrap md5_hex("abc")`).
use strict; use warnings;
use Digest::MD5 qw(md5_hex);

sub wrap { return "wrap(" . $_[0] . ")" }
sub tag  { return "TAG" }

my $x1 = wrap tag();
my $x2 = wrap tag;
my $x3 = wrap tag() . "!";
my $x4 = wrap md5_hex("abc");
my $x5 = 1 ? wrap tag() : "no";
my $x6;
$x6 = wrap tag();
print "$x1\n$x2\n$x3\n$x4\n$x5\n$x6\n";