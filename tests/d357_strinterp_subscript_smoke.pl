use strict; use warnings;
# ${hash{key}} and ${array[idx]} interpolate the element's VALUE (the
# linux-version eval("$sign ${op_map{$op}} 0") shape), not a deref.
my %h = (a => 1, b => 2);
my @ar = (10, 20, 30);
my $k = "a";
print "hash=[${h{$k}}]\n";
print "arr=[${ar[1]}]\n";
print "mid=x${h{b}}y\n";