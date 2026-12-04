# D299c: undeclared package scalars ($x without my/our, no strict) are the
# package global $Pkg::x, shared by subs, qualified names, local, refs.
package Foo;
$VERSION = '1.07';
$count = 0;
sub bump { $count++; return $count }
sub show { "count=$count v=$VERSION" }
package main;
print "1: $Foo::VERSION ", Foo->VERSION, " ", Foo::bump(), Foo::bump(), " ", Foo::show(), " $Foo::count\n";
$total = 10;
sub add { $total += $_[0] }
add(5); add(2);
print "2: $total $main::total $::total\n";
sub peek { return "in sub: $total" } print "3: ", peek(), "\n";
sub loc { local $total = 99; return peek() } print "4: ", loc(), " ", peek(), "\n";
{ no strict "refs"; my $n = "total"; print "5: ", ${$n}, " ", ${"main::total"}, "\n"; }
use vars qw($declared); $declared = "dv"; sub dv { $declared } print "6: ", dv(), "\n";
my $r = eval '$total + 1'; print "7: $r\n";
for $i (1 .. 3) { $sum += $i } print "8: $sum $i\n";
$h = "x"; $h .= "y" for 1 .. 2; print "9: $h\n";
package Bar; $total = "bar"; package main; print "10: $total $Bar::total\n";
$ref = \$total; $$ref = 7; print "11: $total\n";
our $o = 1; $o++; sub og { $o } print "12: ", og(), " $main::o\n";
