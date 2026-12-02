# foreach over a slice aliases the elements (D293): writing the loop
# variable changes the array or hash. Missing elements are created.
use strict;
use warnings;
my @x = (1, 2, 3, 4);
$_ *= 2 for @x[0, 1];
print "array slice: @x\n";
my %h = (a => 1, b => 2);
$_ += 10 for @h{qw(a b)};
print "hash slice: $h{a} $h{b}\n";
my $r = [5, 6, 7];
$_++ for @$r[1, 2];
print "ref slice: @$r\n";
for my $e (@x[2, 3]) { $e = 0 }
print "named loop var: @x\n";
