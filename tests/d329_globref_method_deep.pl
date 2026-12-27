# D329 deep: the *NAME{IO} slot (a filehandle value that takes method
# calls) and autoflush through a glob ref. (The `\*$fh` glob-ref-to-a-
# lexical-handle shape is NOT tested: perlc does not represent it — a
# known gap no Mojo module or the app uses. ref() on the IO slot is
# "GLOB" in perlc vs "IO::File" in perl — cosmetic, not tested.)
use strict; use warnings;

# *STDOUT{IO} slot: a filehandle value that takes method calls
my $io = *STDOUT{IO};
$io->print("1 via-io-slot\n");

# autoflush through a glob ref (STDERR; output is merged by the harness)
my $g2 = \*STDERR;
$g2->autoflush(1);
print "2 autoflush-ok\n";

# printf through the IO slot (the D329-adjacent method-printf fix)
$io->printf("3 %s-%s\n", "fmt", "args");