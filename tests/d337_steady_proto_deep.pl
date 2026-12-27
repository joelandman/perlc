# D337 deep: empty-prototype absorption in more shapes — a chained `+`,
# `-` against an earlier sample, `*`, a comparison, and unparenthesized
# vs parenthesized equivalence. Every bareword `steady_time` must parse
# as a zero-arg call so the following operator is arithmetic, not an
# absorbed argument. All assertions are range-based (perl and perlc run
# at different speeds; the harness merges stderr, so no warnings either).
use strict; use warnings;
use Mojo::Util qw(steady_time);

my $t0 = steady_time;

# chained +: steady_time + 1 + 2 == steady_time() + 3
my $c = steady_time + 1 + 2;
print "1 chain-future=", ($c > $t0 ? 1 : 0), "\n";
print "2 chain-range=", (($c - $t0 >= 2.5 && $c - $t0 <= 3.5) ? 1 : 0), "\n";

# subtraction against the earlier sample: a small positive elapsed time
my $d = steady_time - $t0;
print "3 sub-positive=", ($d > 0 ? 1 : 0), "\n";
print "4 sub-small=", (($d >= 0 && $d < 5) ? 1 : 0), "\n";

# multiplication: steady_time * 1 == steady_time()
my $m = steady_time * 1;
print "5 mul-positive=", ($m > 0 ? 1 : 0), "\n";

# comparison shape
print "6 cmp-gt=", (steady_time > 0 ? 1 : 0), "\n";

# unparenthesized vs parenthesized equivalence (both pure arithmetic)
my $u1 = steady_time + 1;
my $u2 = steady_time() + 1;
print "7 paren-equiv=", (($u1 - $u2 >= -0.5 && $u1 - $u2 <= 0.5) ? 1 : 0), "\n";

# each bareword steady_time is its own call (monotonic, non-decreasing)
my $a = steady_time;
my $b = steady_time;
print "8 two-calls-ordered=", ($b >= $a ? 1 : 0), "\n";