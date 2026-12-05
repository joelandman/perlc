# D299h: rand/srand follow perl's generator, rand() without an argument is
# in [0,1), srand returns the seed, and string ranges count magically.
use strict;
use warnings;
srand(42);
print join(",", map { int(rand(1000)) } 1 .. 5), "\n";
my $s = srand(7);
my $r = rand();
print "$s ", ($r > 0 && $r < 1 ? "in range" : "out: $r"), " ", sprintf("%.6f", $r), "\n";
my @letters = ("a" .. "e");
print "@letters | ", join(",", "aa" .. "ad"), " | ", join(",", "08" .. "11"), "\n";
my $v = "a9"; $v++;
print "$v\n";
