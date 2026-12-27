# D329: a method call on a glob ref. Real perl's `\*STDOUT` dispatches
# via the glob's shared IO slot, so `$globref->print(...)` writes to the
# handle. perlc represents `\*NAME` as a scalar ref wrapping the
# PERL_FILEHANDLE; the dispatch unwraps to the real handle. (ref($g) is
# "SCALAR" in perlc vs "GLOB" in perl — a known cosmetic divergence, not
# tested here.)
use strict; use warnings;

my $g = \*STDOUT;
$g->print("1 hello-from-globref\n");
$g->printf("2 %s=%d\n", "answer", 42);