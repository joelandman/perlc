our $opt_p = our $opt_d = our $opt_v = our $opt_f = '';
print "p[$opt_p]d[$opt_d]v[$opt_v]f[$opt_f]\n";
$opt_p = "P";
print "p2=$opt_p\n";
my $m1 = our $o1 = 3;
print "m1+o1=", $m1 + $o1, "\n";
our $o2 = my $m2 = 4;
print "m2*o2=", $m2 * $o2, "\n";
our $ctr = 0;
while (our $step = 1) { $ctr += $step; if ($ctr > 2) { break_x(); } if ($ctr >= 4) { last } }
sub break_x { $ctr += 0 }
print "ctr=$ctr\n";
our $def = 0;
my $r = (our $inner = 9) * 2;
print "r=$r inner=$inner\n";
print "done\n";
