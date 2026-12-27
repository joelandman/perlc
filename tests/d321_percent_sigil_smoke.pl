# D321: `%` after a bareword is a HASH sigil (hash flattened into the call),
# NOT modulo, when the bareword is STANDALONE and the next token starts an
# identifier. Real perl 5.44 verified: `f %h` and `f % h` (space or no space)
# both flatten the hash into the call. A sigil-prefixed variable name
# (`$n % LC`, `$i % scalar(@arr)`) is ALWAYS modulo — `$name` lexes as
# SCALAR+IDENT, so the token before the name is the sigil. (D320's first
# attempt keyed only on the right side and broke d71_modulo_negative.pl:104
# and fasta.pl:57.) Modulo shapes are unchanged.
use strict; use warnings;
use constant PI => 3;
use constant LC => 40;

sub f { return join(",", sort @_); }   # sort: perl randomizes hash order per process

my %h = (a=>1, b=>2);
my $n = 7;
my @arr = (10,20,30,40,50);
my $i = -1;

# standalone bareword + % + identifier-start  ->  hash flatten
my @r1 = f %h;        print "1 nospace: [@r1]\n";
my @r2 = f % h;       print "2 space:   [@r2]\n";

# sigil-prefixed variable + % + bareword  ->  modulo (the D320 breakers)
print "3 var-const:  ", $n % LC, "\n";
print "4 circ-index: ", $arr[$i % scalar(@arr)], "\n";

# plain modulo, unchanged
print "5 const-int:  ", PI % 2, "\n";
print "6 var-int:    ", $n % 3, "\n";
print "7 lit:        ", 7 % 3, " ", -7 % 3, "\n";