use strict; use warnings;
# D359: a % in a sub prototype must lex as a HASH sigil, not fuse into the
# $% format variable (which swallowed it -> a false "Too many arguments" at
# the call). ($$%) = two scalars + a hash; ($%) = one scalar + a hash.
sub pph ($$%) { my ($x, $y, %z) = @_; return "pph:$x:$y:" . join(",", sort keys %z); }
sub ph  ($%)  { my ($x, %z) = @_; return "ph:$x:" . join(",", sort keys %z); }
print pph(3, 4, b => 2, a => 1), "\n";
print ph(2, a => 1), "\n";
# the collected hash param is a real, usable hash
sub cnt ($$%) { my ($x, $y, %z) = @_; return scalar keys %z; }
print cnt(9, 8, a => 1, b => 2, c => 3), "\n";
sub mut ($%)  { my ($x, %z) = @_; $z{new} = 99; return join(",", map {"$_=$z{$_}"} sort keys %z); }
print mut(1, a => 1), "\n";