# D321 deep: the full `%`-sigil disambiguation surface, verified against
# real perl 5.44. Standalone bareword + `%` + identifier-start flattens the
# hash into the call (space or no space); sigil-prefixed names and every
# other modulo shape are unchanged. Covers the D320 breakers (d71's
# `$arr[$i % scalar(@arr)]`, fasta's `$n % LINELENGTH`) and the keyword /
# tied / array-sigil contexts that must keep working.
use strict; use warnings;
use constant PI => 3;
use constant LC => 40;

# sort: perl randomizes hash iteration order per process (SIPHASH seed)
sub f { return join(",", sort @_); }
sub g { return join("|", sort @_); }
sub tied_stub { return "t"; }

my %h  = (a=>1, b=>2);
my %e;                     # empty
my $n  = 7;
my $a  = -7; my $b = 3;
my @arr = (10,20,30,40,50);
my @bb  = (1,2,3);
my $i   = -1;
my $idx = 1;

# --- standalone bareword + % + identifier-start -> flatten ---
my @r1 = f %h;    print "01 nospace:    [@r1]\n";
my @r2 = f % h;   print "02 space:      [@r2]\n";
my @r3 = g %h;    print "03 other-sub:  [@r3]\n";
my @r4 = f %e;    print "04 empty-hash: [@r4]\n";
my $c = scalar f %h;  print "05 scalar-ctx:  [$c]\n";

# --- sigil-prefixed variable + % + bareword -> modulo (D320 breakers) ---
print "06 var-const:   ", $n % LC, "\n";
print "07 circ-index:  ", $arr[$i % scalar(@arr)], "\n";
print "08 idx-const:   ", $arr[$idx % LC], "\n";

# --- plain modulo, unchanged ---
print "09 const-int:   ", PI % 2, "\n";
print "10 var-int:     ", $n % 3, "\n";
print "11 lit:         ", 7 % 3, " ", -7 % 3, " ", 7 % -3, "\n";
print "12 var-var:     ", $a % $b, "\n";
my %hh = (k=>9);
print "13 elem-mod:    ", $hh{k} % 3, "\n";
print "14 array-mod:   ", scalar(@bb) % 2, "\n";
print "15 arrayelem:   ", $bb[0] % 2, "\n";

# --- keyword / tied contexts ---
my %kh = (z=>1);
print "16 keys:        ", scalar(keys %kh), "\n";
print "17 values:      ", scalar(values %kh), "\n";
print "18 each:        ", (each %kh)[0] // "none", "\n";
sub ret_hash { return %h; }
my @r19 = sort ret_hash(); print "19 return-flat:  [@r19]\n";   # sort: hash order is randomized per process
print "20 tied:        ", tied(%e) ? "y" : "n", "\n";

# --- % after a value (RPAREN/RBRACKET/RBRACE) stays modulo ---
sub n6 { return 6; }
print "21 paren-mod:   ", (n6()) % 4, "\n";
print "22 brack-mod:   ", $arr[0] % 3, "\n";