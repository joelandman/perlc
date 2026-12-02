# foreach slice aliasing (D293): index ranges and index arrays, negative
# and repeated indices, a slice next to other list items, hashref slices,
# last/next inside, nested slice loops, missing elements created, and a
# copied list that must not write back.
use strict;
use warnings;

my @a = (0 .. 9);
$_ = "r$_" for @a[2 .. 4];
print "range idx: @a\n";
my @idx = (0, 9);
$_ = "i$_" for @a[@idx];
print "index array: @a\n";
$_ .= "-neg" for @a[-2, -1];
print "negative: $a[-2] $a[-1]\n";
my @d = (1);
$_ *= 3 for @d[0, 0];
print "repeated index: @d\n";

my @b = (1, 2, 3);
my $s = 100;
$_ += 1 for @b[0, 2], $s, @b;
print "mixed list: @b $s\n";

my $hr = { p => "x", q => "y", z => "keep" };
$_ = uc for @{$hr}{qw(p q)};
print "hashref slice: $hr->{p} $hr->{q} $hr->{z}\n";
for (@$hr{qw(new1 new2)}) { $_ = "made" }
print "created: ", join(",", map { "$_=$hr->{$_}" } sort keys %$hr), "\n";

my @c = (1 .. 6);
for (@c[0 .. 5]) { next if $_ % 2; last if $_ > 4; $_ = "even$_" }
print "next/last: @c\n";

my @grid = ([1, 2], [3, 4]);
for my $row (@grid[0, 1]) { $_ *= 10 for @$row[0, 1] }
print "nested: ", join(" | ", map { "@$_" } @grid), "\n";

my @e = (1);
for (@e[0, 2]) { $_ //= "filled" }
print "gap: ", join(",", map { $_ // "u" } @e), "\n";

my @f = (1, 2, 3);
$_ *= 100 for (my @copy = @f[0, 1]);
print "copy only: @f\n";
