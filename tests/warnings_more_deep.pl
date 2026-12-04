# D299e: the categories beyond uninitialized/numeric, in depth, vs perl.
use warnings;
$| = 1;
my $s = "abc";
# substr
my $t = substr($s, 5, 1); $t = substr($s, 2, 9); $t = substr($s, 3); $t = substr($s, 4); $t = substr($s, -9, 1);
{ no warnings 'substr'; $t = substr($s, 7); }
# closed and unopened filehandles
open(my $fh, "<", $0) or die; close $fh;
print $fh "x"; printf $fh "%s", "y"; my $l = <$fh>; my @all = <$fh>;
print NOSUCH "y"; print NOSUCH "y2";
open(NAMED, "<", $0) or die; close NAMED; my $n2 = <NAMED>; print NAMED "z";
{ no warnings 'closed'; print $fh "q"; }
{ no warnings 'io'; print $fh "q"; }
# sprintf / printf arguments
my $f;
$f = sprintf("%s %s", 1); $f = sprintf("%s", 1, 2); $f = sprintf("%d", "12abc");
$f = sprintf("%.2f %x", "x1", "zz"); $f = sprintf("%s"); $f = sprintf("%%");
$f = sprintf('%2$s %1$s', "a", "b"); $f = sprintf('%2$s', "a", "b", "c");
$f = sprintf("%*d", 5, 3); $f = sprintf("%*d", 5); $f = sprintf("%c", "q");
$f = sprintf("%s", undef); $f = sprintf("%y", 1); $f = sprintf("%v d", "1.2");
print "[$f]\n";
printf("%s %s\n", "only"); printf STDOUT ("%d\n", "9z");
{ no warnings 'redundant'; $f = sprintf("%s", 1, 2); }
{ no warnings 'missing'; $f = sprintf("%s %s", 1); }
# deep recursion: at depth 100, each time; undone by die
sub deep { my $n = shift; return $n ? deep($n - 1) : 0 }
deep(150); deep(50); deep(101);
sub thrower { my $n = shift; die "bottom\n" if $n == 0; thrower($n - 1) }
for (1 .. 2) { eval { thrower(105) } }
{ no warnings 'recursion'; sub quiet { my $n = shift; $n ? quiet($n - 1) : 0 } } quiet(200);
sub fib { my $n = shift; return $n < 2 ? $n : fib($n - 1) + fib($n - 2) } print fib(18), "\n";
# FATAL / NONFATAL
my $x;
{ use warnings FATAL => 'all'; my $ok = eval { my $c = "a" . $x; 1 }; print "1: $@" unless $ok; }
{ use warnings FATAL => qw(numeric); no warnings 'uninitialized';
  my $ok = eval { my $nn = "z" + 1; 1 }; print "2: $@" unless $ok; my $c = "b" . $x; print "2: ok\n"; }
{ use warnings FATAL => 'all'; { use warnings NONFATAL => 'all'; my $c = "c" . $x; print "3: nonfatal\n"; } }
{ use warnings FATAL => 'substr'; my $ok = eval { my $u = substr($s, 9); 1 }; print "4: $@" unless $ok; }
{ use warnings FATAL => 'io'; my $ok = eval { print $fh "w"; 1 }; print "5: $@" unless $ok; }
{ use warnings FATAL => 'all'; my $ok = eval { my $u = sprintf("%s"); 1 }; print "6: $@" unless $ok; }
{ use warnings FATAL => 'recursion'; my $ok = eval { deep(110); 1 }; print "7: $@" unless $ok; }
deep(120);
print "end\n";
