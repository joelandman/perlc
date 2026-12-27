# D325: `%{ $h->{t} // {} }` — the `//` RHS is a fresh anon hash the ref
# solely owns; perl_deref_hash returns the ref's INTERNAL PerlHash* (borrow),
# and the old freeIfOwned freed the ref BEFORE the flatten read the hash
# (segfault in hash_key_pv). freeDerefSource defers the free to the
# statement's end (the D299 mortal list). Both the missing-key (// {} RHS
# evaluated) and existing-key shapes.
use strict; use warnings;

my $h  = { t => { x => 1, y => 2 } };
my $h2 = {};

my %a = ( base => 0, %{ $h->{t} // {} } );
my %b = ( base => 0, %{ $h2->{t} // {} } );

print "1 a=[", join(",", sort map { "$_=$a{$_}" } keys %a), "]\n";
print "2 b=[", join(",", sort map { "$_=$b{$_}" } keys %b), "]\n";

# the ref is still valid after the flatten (not freed)
my $r = $h->{t};
print "3 ref-alive=[", ref($r), "] x=", $r->{x}, "\n";

# repeated in a loop (the mortal list truncates per statement)
my $sum = 0;
for my $i (1 .. 3) {
    my %c = ( i => $i, %{ $h2->{t} // {} } );
    $sum += $c{i};
}
print "4 loop-sum=$sum\n";