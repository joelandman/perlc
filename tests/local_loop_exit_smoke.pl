# `local` inside a loop body is restored when last/next leave the body
# (D295); it used to leak past the loop.
use strict;
use warnings;
our $x = "orig";
for my $i (1 .. 3) { local $x = "loc$i"; last }
print "after last: $x\n";
for my $i (1 .. 3) { local $x = "n$i"; next }
print "after next: $x\n";
