# D299f: compile-time warnings, deeper. Perl voids each sub body, loop
# body, map/grep/sort block and value-position do/eval block when it is
# compiled, and the rest of the main program at the end; constants are
# folded first and shown as perl's pv_pretty does.
use strict;
use warnings;
my $x = 2;
my %h = (k => { j => 1 });
my $r = [1, 2];
my $hr = \%h;
my $sr = \$x;
our @ga = (1);

# order: inner loop first, then the sub's own statements, then the redefine
sub s1 {
    "s1a";
    for (1) { "s1loop" }
    while (0) { "s1while" }
    "s1b";
    1;
}
sub s1 { 2 }
my $code = sub { "anon"; 3 };
my @m = map { "inmap"; $_ } 1, 2;
my @g = grep { "ingrep"; 1 } 1;
my $d = do { "indo"; 4 };
my $e = eval { "ineval"; 5 };
do { "voiddo" };
eval { "voideval" };

# folded constants
-1;
1 + 2;
2 * 3;
7 / 2;
1 / 3;
2 ** 10;
"a" . "b";
"ab" x 3;
1e20;
0.5;
-0.0;
1 - 1;
"0";
"1";
"";
hex "ff";
oct "0x1f";
chr 65;
ord "a";
length "four";
uc "up";
sqrt 16;
"3" + 4;
~0;
"tab\there\n";
'q"uote\\';
"\e\a\x01";
"a long string that goes on and on and on for a while";
"\t\t\t\t\t\t\t\t\t\t\t\t\t\t\t\t\t";
__PACKAGE__;

# variables and elements
$x;
@ga;
%h;
$$sr;
@$r;
%$hr;
$r->[0];
$hr->{k};
$h{k}{j};
@$r[0, 1];
@h{"k", "k"};
"interp $x";
"$x";
(5, 6);
qw(qa qb);

# operators
$x - 1;
$x * 2;
$x / 2;
$x % 2;
$x ** 2;
$x x 2;
$x != 1;
$x < 1;
$x > 1;
$x <= 1;
$x >= 1;
$x <=> 1;
$x ne "a";
$x lt "a";
$x gt "a";
$x le "a";
$x ge "a";
$x cmp "a";
$x & 1;
$x | 1;
$x ^ 1;
$x << 1;
$x >> 1;
-$x;
!$x;
~$x;
$x ? "yes" : "no";
$x ? 1 : 0;
$x || "dflt";
$x && "and";
$x // "dor";
$x eq "a" or 0;

# builtins
ref $x;
lc $x;
ucfirst $x;
lcfirst $x;
join ",", @ga;
sprintf "%d", $x;
sort @ga;
reverse @ga;
abs $x;
int $x;
hex $x;
oct $x;
chr $x;
ord $x;
sqrt $x;
index "abc", "b";
rindex "abc", "b";
substr "abc", 1;
wantarray;
time;
{};
\@ga;

# statement forms
"modif" if $x;
"unless" unless !$x;
"never" if 0;
$x foreach 1;
1 for 1;
$x while 0;
if ($x) { "ifb" } elsif ($x > 5) { "elsifb" } else { "elseb" }
unless ($x) { "unlessb" }
for (my $i = 0; $i < 0; $i++) { "cfor" }

# a sub's last statement and an if/else at the end of a sub are its value
sub lastval { "val" }
sub lastif { if ($x) { "t" } else { "f" } }
# redefine with package names
sub P::f { 1 }
sub P::f { 2 }
package P;
sub g { 1 }
sub g { 2 }
package main;

# lexical scoping of the categories
{
    no warnings;
    "silent";
    sub quietsub { 1 }
    sub quietsub { 2 }
}
{
    no warnings 'void';
    "novoid";
}
"loud";
{
    no warnings 'all';
    use warnings 'void';
    "voidonly";
    sub vo { 1 }
    sub vo { 2 }
}

# $|=1 without spaces (one token, D299f) and binmode FH => LAYER
$|=1;
print "autoflush=$|\n";
{ local $| = 0; print "local=$|\n"; }
print "after=$|\n";
binmode STDOUT => ":raw";
print "s1=", s1(), " code=", $code->(), " m=@m g=@g d=$d e=$e\n";
print "lastval=", lastval(), " lastif=", lastif(), " pf=", P::f(), " pg=", P::g(), "\n";
"the end";
# END blocks run even when the program exits before reaching them
END { print "end block 1\n" }
exit 0;
END { print "end block 2\n" }
