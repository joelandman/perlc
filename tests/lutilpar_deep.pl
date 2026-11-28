#!/usr/bin/env perl
# Item 19 deep: sum / min / max over a large int list take perlc's ordered i64
# join (bound 13005 >= PERLC_AUTOPAR_MIN) and MUST stay byte-identical to the
# sequential computation real perl performs.
use strict; use warnings;
use List::Util qw(sum min max);

my @nums = map { $_ % 100 } (0..13004);
print "sum=", sum(@nums),          "\n";
print "min=", min(@nums),          "\n";
print "max=", max(@nums),          "\n";
print "summap=", sum(map { $_ * 2 + 1 } (0..13004)), "\n";
print "done\n";
