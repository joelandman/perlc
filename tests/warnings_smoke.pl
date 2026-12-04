# perl's run-time warnings under `use warnings` (D299d): uninitialized
# values (named as perl names them) and non-numeric arguments, on STDERR.
use strict;
use warnings;
$| = 1;
my ($x, %h);
my $s = "value: " . $x;
my $n = $x + 1;
$s = "$h{k}";
$n = "3 apples" * 2;
{ no warnings; $s = "quiet" . $x; }
print "done $n\n";
