use strict; use warnings;
# D359: a % in a sub prototype must lex as a HASH sigil, not be swallowed by
# the $% format-variable fusion. ($$%) = two scalars + a hash param.
sub e ($$%) { my ($x, $y, %z) = @_; return "e:$x:$y:" . join(",", sort keys %z); }
print e(7, 8, b => 2, a => 1), "\n";