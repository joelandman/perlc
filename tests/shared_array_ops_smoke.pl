# Each push/shift on a `: shared` array is atomic (D291): worker threads
# draining one queue each get distinct items, so the totals add up.
use strict;
use warnings;
use threads;
use threads::shared;
my @queue : shared = (1 .. 2000);
my @done  : shared;
my @workers = map {
    threads->create(sub {
        my ($sum, $n) = (0, 0);
        while (defined(my $item = shift @queue)) { $sum += $item; $n++; push @done, $item; }
        return $sum;
    })
} 1 .. 4;
my $total = 0;
$total += $_->join for @workers;
print "total=$total done=", scalar(@done), " left=", scalar(@queue), "\n";
