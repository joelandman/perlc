# D369 smoke: comma expressions in control-flow conditions. Before this,
# `while ($a = f(), $a < 3)` (LWP/Protocol.pm:167) was a hard parse error
# ("expected ) but got ','"). A comma expression is an ArrayLit in perlc —
# scalar/boolean context yields the LAST element with all elements evaluated
# (side effects preserved), exactly perl's comma-operator semantics.
my $i = 0;
while ($i = $i + 1, $i < 3) { print "$i "; }
print "\n";
my $a;
if ($a = 5, $a > 3) { print "big\n"; }