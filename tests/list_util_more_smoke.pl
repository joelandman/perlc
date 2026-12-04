# D299f: the List::Util functions beyond sum/min/max/first/any/all/none/
# uniq/reduce (they used to die "Undefined subroutine").
use strict;
use warnings;
use List::Util qw(maxstr minstr sum0 product shuffle uniqnum pairs pairkeys
                  pairvalues pairmap head tail zip mesh reductions notall);
print maxstr("pear", "apple", "zoo"), " ", minstr("pear", "apple"), "\n";
print sum0(), " ", sum0(1, 2.5), " ", product(2, 3, 4), " ", product(), "\n";
print join(",", sort { $a <=> $b } shuffle(3, 1, 2)), "\n";
print join(",", uniqnum(1, "1.0", 2, 3, 3.0)), "\n";
print join(";", map { "$_->[0]=$_->[1]" } pairs(a => 1, b => 2)), "\n";
print join(",", pairkeys(a => 1, b => 2)), " ", join(",", pairvalues(a => 1, b => 2)), "\n";
print join(",", pairmap { "$a:$b" } (x => 1, y => 2)), "\n";
print join(",", head(2, 1 .. 5)), " ", join(",", tail(2, 1 .. 5)), "\n";
print join(";", map { "@$_" } zip([1, 2], ["a", "b"])), " ", join(",", mesh([1, 2], ["a", "b"])), "\n";
print join(",", reductions { $a + $b } 1 .. 4), "\n";
print((notall { $_ > 0 } 1, 2, -1) ? "notall\n" : "all\n");
