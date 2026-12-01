#!/usr/bin/env perl
# perlc-flags: -O2
# Unboxed int/float locals updated inside eval {} keep the update after a
# die out of the eval (setjmp/longjmp vs register promotion at -O2).
use strict;
use warnings;

sub fsum { my $s = 0.0; eval { $s += 5.5; die "x\n"; }; return $s; }
sub isum { my $n = 0;   eval { $n += 5;   die "x\n"; }; return $n; }
sub retry {
    my $c = 0;
    while ($c < 3) { eval { $c++; die "again\n"; }; }
    return $c;
}
printf "fsum=%.2f\n", fsum();
print "isum=", isum(), "\n";
print "retry=", retry(), "\n";
{ my $t = 1.5; eval { $t *= 2; die "x\n" }; print "blk=$t\n"; }
