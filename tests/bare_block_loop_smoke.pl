#!/usr/bin/env perl
# A bare block is a loop that runs once: last/next leave it, redo restarts
# it, and a labelled bare block is a target (the SWITCH idiom).
use strict;
use warnings;

my $x = 2;
SWITCH: {
    if ($x == 1) { print "one\n"; last SWITCH; }
    if ($x == 2) { print "two\n"; last SWITCH; }
    print "default\n";
}
{ print "in\n"; last; print "never\n"; }
for my $i (1 .. 2) { { next if $i == 1; print "inner $i\n"; } print "outer $i\n"; }
print "end\n";
