# D299e: more run-time warning categories: substr, closed/unopened
# filehandles, sprintf/printf arguments, deep recursion, and FATAL.
use warnings;
$| = 1;
my $s = "abc";
my $t = substr($s, 5, 1);
open(my $fh, "<", $0) or die; close $fh;
print $fh "x";
my $f = sprintf("%s %s", 1);
sub deep { my $n = shift; return $n ? deep($n - 1) : 0 } deep(120);
{
    use warnings FATAL => 'uninitialized';
    my $x;
    my $ok = eval { my $c = "a" . $x; 1 };
    print "fatal: $@" unless $ok;
}
print "done\n";
