# Shared-array atomicity (D291): concurrent shift/pop/push/unshift and
# element += on a `: shared` array from several threads at once. Element
# updates go through lock() (a single += is two operations in perl too);
# the stores into slots no other thread touches need no lock. Every
# printed total is independent of scheduling.
use strict;
use warnings;
use threads;
use threads::shared;

my @queue  : shared = (1 .. 3000);
my @out    : shared;
my @counts : shared = (0) x 8;
my @slots  : shared;

my @t;
for my $w (0 .. 3) {
    push @t, threads->create(sub {
        my $got = 0;
        while (1) {
            my $item = ($w % 2) ? pop @queue : shift @queue;
            last unless defined $item;
            $got += $item;
            push @out, $item if $item % 3 == 0;
            unshift @out, -$item if $item % 5 == 0;
            { lock(@counts); $counts[$item % 8] += 1; }
            $slots[$item] = $item * 2;
        }
        return $got;
    });
}
my $sum = 0;
$sum += $_->join for @t;
my ($pos, $neg) = (0, 0);
for (@out) { $_ > 0 ? $pos++ : $neg++ }
my $slot_ok = grep { defined $slots[$_] && $slots[$_] == 2 * $_ } 1 .. 3000;
print "sum=$sum\n";
print "multiples of 3: $pos, of 5: $neg\n";
print "counts: @counts\n";
print "slots filled: $slot_ok\n";
print "queue left: ", scalar(@queue), "\n";
