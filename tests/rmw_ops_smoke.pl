# Read-modify-write operators found broken while landing D299: `**=`,
# `%` / `%=` after a subscript, `$x++` on undef, op= through a reference
# to a named array, and `$a[-N]++` before the start of the array.
my $z = 10; $z **= 2;
my %h = (a => 10); $h{a} %= 7;
my @b = (1, 2, 3); my $br = \@b; $br->[0] *= 3; $br->[1] += 5;
my $u; my $old = $u++;
print "z=$z h=$h{a} mod=", $h{a} % 2, " b=@b old=$old u=$u\n";
eval { $b[-9]++ }; print "err: $@";
