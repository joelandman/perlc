# D326: Scalar::Util::weaken / refaddr native dispatch. weaken was in
# userShadowsNative but had no dispatch, so `weaken $self` (17 call sites
# in the Mojo tree) died "Undefined subroutine". perlc has no
# mark-and-sweep, so weaken is a no-op that returns undef (matching perl
# 5.44's return); refaddr gives the referent's address. A strong ref keeps
# the referent alive (weaken only weakens the passed ref).
use strict; use warnings;
use Scalar::Util qw(weaken refaddr);

my $r = { a => 1 };
my $strong = $r;
weaken $r;
print "1 alive=[", ref($r), "]\n";
print "2 addr-stable=", (refaddr($r) == refaddr($strong) ? "y" : "n"), "\n";

my $s = { b => 2 };
print "3 distinct=", (refaddr($r) != refaddr($s) ? "y" : "n"), "\n";
print "4 undef-safe=", (defined refaddr(undef) ? "y" : "n"), "\n";

my $w = weaken $s;
print "5 weaken-returns-undef=", (defined $w ? "n" : "y"), "\n";