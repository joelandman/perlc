# D335: Mojo::Util::MONOTONIC and steady_time. Real Mojo::Util computes
# MONOTONIC = !!clock_gettime(CLOCK_MONOTONIC) (always true on Linux, via
# `use constant` — NOT exported) and steady_time = that clock's seconds
# (exported). perlc treats Mojo::Util as a native module, so the .pm's
# monkey_patch never runs and these names would otherwise fall through to
# undef — breaking every Mojo reactor timer deadline. Both are now native
# (perl_util_call). MONOTONIC is only reachable qualified (it is not in
# @EXPORT_OK); steady_time is tested both qualified and imported.
# Deterministic parts: MONOTONIC is true, steady_time is positive and
# non-decreasing.
use strict; use warnings;
use Mojo::Util qw(steady_time);

my $t1 = steady_time();
my $t2 = steady_time();
print "1 positive=", ($t1 > 0 ? 1 : 0), "\n";
print "2 ordered=", ($t2 >= $t1 ? 1 : 0), "\n";
print "3 numeric=", ($t1 =~ /^[\d.]+$/ && $t1 > 0 ? 1 : 0), "\n";

print "4 qual-monotonic=", (Mojo::Util::MONOTONIC ? 1 : 0), "\n";
my $t3 = Mojo::Util::steady_time;
print "5 qual-positive=", ($t3 > 0 ? 1 : 0), "\n";
print "6 qual-ordered=", ($t3 >= $t2 ? 1 : 0), "\n";