# D299f: compile-time warnings: "Useless use of ... in void context" and
# "Subroutine NAME redefined", printed before the program runs.
use strict;
use warnings;
print "start\n";
my $x = 1;
my @a = (1, 2);
our $g = 3;
"a string";
42;
1; 0; undef;
$x;
@a;
$g;
$x + 1;
$x . "s";
$x == 2;
$x eq "s";
$a[0];
length $x;
defined $x;
[1];
\$x;
sub once_a { "notlast"; return 1 }
sub once_a { 2 }
for my $i (1) { "inloop" }
{
    no warnings 'void';
    "quiet";
}
{
    no warnings 'redefine';
    sub twice { 1 }
    sub twice { 2 }
}
print "x=", once_a(), " t=", twice(), "\n";
$| = 0;
print "end\n";
"final";
