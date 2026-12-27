# D353 deep: slice-WRITE autovivification beyond the smoke shapes — three-level
# chains, a mixed hash/array chain (@{$a->{x}[0]}{j}), two-level array slices,
# writes through a DEFINED ref base (filled in place, same container — the D346b
# contract), read-back after write (individually and as a slice), a write
# autovivified by one statement then read back by another (D353 write + D352
# read interacting), accumulating multiple slice writes onto one base, overwriting
# existing keys, and string/numeric values.
#
# Every value printed is defined; no hash iteration; the defined-NON-REF base
# case is deliberately excluded (perl dies on it — see the smoke test).
use strict;
use warnings;

# 1. three-level chain: every level autovivifies
my $z = {};
@{$z->{p}{q}{r}}{qw(k)} = (7);
print "1 vals=", $z->{p}{q}{r}{k},
      " chain=", (exists $z->{p} ? "y" : "n"), (exists $z->{p}{q} ? "y" : "n"),
      (exists $z->{p}{q}{r} ? "y" : "n"), "\n";

# 2. mixed chain: hash -> array index -> hash slice
my $a = {};
@{$a->{x}[0]}{qw(j)} = (5);
print "2 exists a->{x}=", (exists $a->{x} ? "y" : "n"),
      " ref=", (ref($a->{x}) || "none"), " j=", $a->{x}[0]{j}, "\n";

# 3. two-level array slice write
my $q2 = {};
@{$q2->{c}{d}}[0] = (5);
print "3 exists c=", (exists $q2->{c} ? "y" : "n"),
      " ref c{d}=", (ref($q2->{c}{d}) || "none"), " val=", $q2->{c}{d}[0], "\n";

# 4. a DEFINED ref base is filled in place (same container — D346b contract)
my $c = {};
$c->{box} = {};
my $before = $c->{box};
@{$c->{box}}{qw(x y)} = (1, 2);
print "4 same-container=", ($before == $c->{box} ? "y" : "n"),
      " x=", $c->{box}{x}, " y=", $c->{box}{y}, "\n";

# 5. read-back after write: as a slice and individually
my $rb = {};
@{$rb->{h}}{qw(a b c)} = (1, 2, 3);
my @got = @{$rb->{h}}{qw(a b c)};
print "5 n=", scalar(@got), " slice=", join(",", @got),
      " ind=", $rb->{h}{a}, ",", $rb->{h}{b}, ",", $rb->{h}{c}, "\n";

# 6. a write autovivified by one statement, read back by another (D353+D352)
my $u = {};
@{$u->{st}}{qw(m n)} = (10, 20);
my @back = @{$u->{st}}{qw(m n)};
print "6 vals=", join(",", @back), "\n";

# 7. multiple slice writes accumulate onto one base
my $m = {};
@{$m->{h}}{qw(a b)} = (1, 2);
@{$m->{h}}{qw(c d)} = (3, 4);
print "7 a=", $m->{h}{a}, " b=", $m->{h}{b}, " c=", $m->{h}{c}, " d=", $m->{h}{d}, "\n";

# 8. overwriting an existing key via a slice write
my $w = {};
@{$w->{h}}{qw(k)} = (1);
@{$w->{h}}{qw(k)} = (2);
print "8 k=", $w->{h}{k}, "\n";

# 9. string and numeric values
my $sv = {};
@{$sv->{h}}{qw(name ver)} = ("widget", 42);
print "9 name=", $sv->{h}{name}, " ver=", $sv->{h}{ver}, "\n";