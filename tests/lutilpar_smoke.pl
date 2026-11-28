#!/usr/bin/env perl
# Item 19: List::Util i64 folds (sum / min / max) over an int list are the same
# ordered i64 join as `$s +=`. Float folds stay sequential (IEEE add is not
# associative). Smoke: sequential path, byte-identical to real perl.
use strict; use warnings;
use List::Util qw(sum min max);

my @nums = (3, 1, 4, 1, 5, 9, 2, 6);
print "sum=", sum(@nums),        "\n";      # 31
print "min=", min(@nums),        "\n";      # 1
print "max=", max(@nums),        "\n";      # 9
print "summap=", sum(map { $_ * 2 } (1..100)), "\n";  # 10100
print "done\n";
