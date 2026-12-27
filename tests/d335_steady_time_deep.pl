# D335 deep: the reactor's actual consumption shapes — deadline arithmetic
# (now - deadline <= 0), the monotonic-vs-epoch distinction (steady_time
# must NOT be wall-clock: the two differ by more than a hair on any real
# system, but both are positive here so only the arithmetic is compared),
# and steady_time inside a loop staying non-decreasing.
use strict; use warnings;
use Mojo::Util qw(steady_time);

# deadline arithmetic: the IOLoop timer shape
my $deadline = steady_time() + 0.05;
my $now1 = steady_time();
print "1 pending=", ($now1 <= $deadline ? 1 : 0), "\n";

# burn a little time, then the clock must have advanced
my $sum = 0;
$sum += $_ for (1 .. 2_000_000);
my $now2 = steady_time();
print "2 elapsed-passed=", ($now2 > $now1 ? 1 : 0), "\n";

# a loop of samples is non-decreasing
my $prev = steady_time();
my $mono = 1;
for my $i (1 .. 1000) {
    my $t = steady_time();
    $mono = 0 if $t < $prev;
    $prev = $t;
}
print "4 loop-monotonic=", ($mono ? 1 : 0), "\n";

# steady_time is a float (has a fraction OR is a large int — just must not
# be a string that fails numeric comparison)
my $t = steady_time();
print "5 numeric-cmp=", ($t > 0 && $t < 1e12 ? 1 : 0), "\n";