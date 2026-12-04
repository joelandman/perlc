# D299d: run-time warnings vs perl: which operations warn, the variable
# names, the op names, scoping (`no warnings`, categories, subs, files),
# $SIG{__WARN__}, once-per-value numeric warnings, odd hash assignments.
use strict;
use warnings;
use lib 'tests/lib';
use D299Warn qw(joined);
$| = 1;
my ($x, $y, %h, @a);
my $k = "kk"; my $i = 2;
my $s; my $n;
# binary ops, both operand orders, constants and variables
$s = "a" . $x; $s = $x . $y; $s = "a$x" . "b$y";
$n = $x + 1; $n = 1 - $x; $n = $x * $y; $n = $x / 1; $n = $x % 2; $n = $x ** 2;
$n = ($x == 1); $n = ($x != $y); $n = ($x < 1); $n = ($x >= 2); $n = ($x <=> 1);
$n = ($x eq "a"); $n = ($x ne $y); $n = ($x lt "a"); $n = ($x cmp "a");
$s = $x x 2; $n = -$x;
# element names: constant and variable keys, existence in match mode
$s = $h{k} . ""; $s = $a[0] . ""; $s = $h{$k} . ""; $s = $a[$i] . ""; $s = $a[-1] . "";
my $str = "x"; $s = $str . $h{1}; my @b = (undef); $s = $str . $b[0];
# interpolation
$s = "$x"; $s = "v=$x;"; $s = "@a[0,1]" if 0;
# print / printf / sprintf / join
print STDOUT "p:", $x, "\n"; printf "%s%s\n", "q", $y;
$s = sprintf("%s-%s", $x, "z"); $s = join(",", 1, $x); $s = join($x, 1, 2);
# builtins
$s = lc($x); $s = uc $x; $s = ucfirst($x); $s = lcfirst($x);
$n = abs($x); $n = int($x); $n = sqrt($x // 0); $n = ord($x); $s = chr($x // 65); $n = hex($x); $n = oct($x);
$n = index($x, "a"); $n = rindex("abc", $x);
my @p = split /,/, $x;
$s = $x; $s =~ s/a/b/; $n = ($x =~ /a/);
{ local $_ = undef; $n = /a/; }
my $c; chomp($c);
# no warning: assignment ops, ++, defined, //, length, boolean tests
my $q; $q .= "a"; my $r; $r++; my $t; $t += 1; my $u; $u ||= 1;
$n = defined($x) ? 1 : 0; $s = $x // "d"; $n = length($x); if ($x) { } $n = !$x;
# package variables and our
our $g; $s = "a" . $g;
{ package Other; our $ov; my $v = "a" . $ov; }
# non-numeric arguments: once per value, again after reassignment
$n = "abc" + 1; $n = "3x" * 2; $n = "" + 0; $n = " 12 " + 0; $n = "1e5" + 0; $n = "inf" + 0;
my $v = "q"; for (1 .. 3) { $n = $v + 1 } $v = "r"; $n = $v + 1; $n = $v * 2;
for (1 .. 2) { $n = "lit" + 1 }
sub numify { my $sv = shift; return $sv + 0 } numify("w1"); numify("w2");
$n = "12abc" + 0; $n = "0x10" + 0; $n = "tab\there" + 0; $n = "nl\n" + 0; $n = ("z" x 70) + 0;
# odd hash assignments
my %odd = (1, 2, 3); my $ah = { 1, 2, 3 }; my %rf = ([1]);
# scoping
{ no warnings; $s = "q" . $x; $n = "abc" + 1; }
{ no warnings 'uninitialized'; $s = "q" . $x; $n = "nouninit" + 1; }
{ no warnings 'numeric'; $s = "n" . $x; $n = "nonumeric" + 1; }
sub in_sub { return "in sub " . $_[0] } in_sub(undef);
sub later_scope { no warnings; return "x" . $_[0] } later_scope(undef);
# a module's own `use warnings` covers only its file
my $j = joined(undef, "b");
# $SIG{__WARN__} receives the warning
{
    local $SIG{__WARN__} = sub { print "caught: $_[0]" };
    $s = "sig" . $x;
    $n = "sigarg" + 0;
}
# untie while the tie object is still referenced
package TS; sub TIESCALAR { bless {}, shift } sub FETCH { 1 } sub STORE {}
package TH; sub TIEHASH { bless {}, shift } sub FETCH { 1 } sub STORE {} sub FIRSTKEY {} sub NEXTKEY {}
package main;
{ my $tx; my $obj = tie $tx, 'TS'; untie $tx; }
{ my $ty; tie $ty, 'TS'; untie $ty; }
{ my %th; my $o2 = tie %th, 'TH'; my $o3 = $o2; untie %th; }
{ my $tz; tie $tz, 'TS'; my $tt = tied $tz; untie $tz; }
{ no warnings 'untie'; my $tw; my $ob = tie $tw, 'TS'; untie $tw; }
print "end\n";
