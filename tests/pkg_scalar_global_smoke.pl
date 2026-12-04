# An undeclared scalar ($x with no my/our, no strict) is the package
# global $Pkg::x (D299c): subs and the qualified name see one variable.
package Counter;
$count = 0;
sub bump { $count++ }
package main;
Counter::bump() for 1 .. 3;
$total = 5;
sub show { "total=$total" }
print "$Counter::count ", show(), " $main::total\n";
