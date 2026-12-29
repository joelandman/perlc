use strict; use warnings;
# ${hash{key}} / ${array[idx]} string interpolation — the element's value, not
# a deref. Found via linux-version's eval("$sign ${op_map{$op}} 0"), which
# perlc mis-compiled as the call op_map({$op}) ("Undefined subroutine
# &main::op_map" + "odd number of elements in anonymous hash").
my %h = (a => 1, b => 2);
my @ar = (10, 20, 30);
my $k = "a"; my $i = 2;
# the exact linux-version shape: a hash element inside a larger interpolated
# string that is then eval'd
my %op_map = qw(lt < le <= eq == ge >= gt >);
my $op = "lt"; my $sign = -1;
my $r = eval("$sign ${op_map{$op}} 0");
print "eval_op=", ($r // "undef"), "\n";
print "arr_var=[${ar[$i]}]\n";
print "txt=[v${h{$k}}w]\n";
print "bare=[${h{b}}]\n";
# regression guards: the ${EXPR} deref forms and a bare ${name} must be
# unaffected by the new subscripted-element arm.
my $scalar = "S"; my $ref = \$scalar;
print "deref=[${$ref}]\n";
print "simple=[${scalar}]\n";
# a subscripted element used where a plain scalar is expected
my $t = "n=${h{a}}\n";
print "assign=$t";