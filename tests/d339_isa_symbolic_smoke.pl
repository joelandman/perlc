# D339: an @ISA mutation through a symbolic array lvalue (the D338
# mechanism) must merge into the ISA lookup table, not just the glob stash.
# `unshift @{"C::ISA"}, 'B'` after `our @ISA = ('A')` makes C inherit from
# BOTH: ->a resolves via A, ->b via B, isa() is true for both, and the
# @C::ISA stash itself lists both. Found via the app's render helpers
# mutating ISA symbolically.
use strict; use warnings;

package A;
sub a { return "A-a" }

package B;
sub b { return "B-b" }

package C;
our @ISA = ('A');

no strict 'refs';
unshift @{"C::ISA"}, 'B';
use strict 'refs';

package main;
my $c = bless {}, 'C';
print "1 a=", $c->a, "\n";
print "2 b=", $c->b, "\n";
print "3 isaA=", ($c->isa('A') ? 1 : 0), "\n";
print "4 isaB=", ($c->isa('B') ? 1 : 0), "\n";

no strict 'refs';
print "5 isa-list=[", join(",", sort @C::ISA), "]\n";