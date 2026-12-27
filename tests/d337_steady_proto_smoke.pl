# D337: steady_time's prototype. Real Mojo::Util defines steady_time with
# an EMPTY prototype; with a non-empty prototype `steady_time + $x`
# ABSORBS the `+ $x` as an argument instead of parsing it as arithmetic.
# perlc now registers an empty prototype for steady_time whenever
# Mojo::Util is in use (main.cpp), so the binary-plus form parses as
# arithmetic: `steady_time + 1` is steady_time() + 1, about one second
# AHEAD of the next sample, not the next sample itself.
use strict; use warnings;
use Mojo::Util qw(steady_time);

# the absorption shape: `steady_time + 1` adjacent, no parens
my $u = steady_time + 1;
my $now = steady_time;
print "1 diff-about-one=", (($u - $now >= 0.5 && $u - $now <= 1.5) ? 1 : 0), "\n";

# steady_time() + $x with a variable
my $x = 2.5;
my $v = steady_time + $x;
print "2 var-plus-gt=", ($v > $now ? 1 : 0), "\n";
print "3 var-diff=", (($v - $now >= 2.0 && $v - $now <= 3.0) ? 1 : 0), "\n";

# paren form still fine
my $p = steady_time();
print "4 paren-positive=", ($p > 0 ? 1 : 0), "\n";

# and steady_time on its own (the bareword-call shape)
my $q = steady_time;
print "5 bare-positive=", ($q > 0 ? 1 : 0), "\n";