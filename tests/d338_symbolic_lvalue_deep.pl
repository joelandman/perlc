# D338 deep: computed symbolic targets in loops (the name changes per
# iteration), interleaved pushes to two names through one variable, and
# the same container reached by both the symbolic lvalue and the named
# variable. Reads go through the named form — symbolic reads are still
# open.
use strict; use warnings;
no strict 'refs';        # the whole test writes through @{"$name"} forms
no warnings 'once';      # the named read-backs each touch a var once

# per-iteration computed names
for my $i (1 .. 3) {
    my $n = "bucket_$i";
    push @{"$n"}, "item-$i";
    push @{"$n"}, "extra-$i";
}
print "1 b1=[", join(",", @main::bucket_1), "]\n";
print "2 b2=[", join(",", @main::bucket_2), "]\n";
print "3 b3=[", join(",", @main::bucket_3), "]\n";

# one variable, two containers, interleaved
my $slot = "alpha";
push @{"$slot"}, "a1";
$slot = "beta";
push @{"$slot"}, "b1";
$slot = "alpha";
push @{"$slot"}, "a2";
print "4 alpha=[", join(",", @main::alpha), "]\n";
print "5 beta=[", join(",", @main::beta), "]\n";

# the named variable sees the symbolic pushes (same container)
my $shared = "gamma";
push @{"$shared"}, "g1";
push @main::gamma, "g2";          # named form appends too
print "6 gamma=[", join(",", @main::gamma), "]\n";

# unshift through a computed name
my $tail = "delta";
push @{"$tail"}, "d-last";
unshift @{"$tail"}, "d-first";
print "7 delta=[", join(",", @main::delta), "]\n";