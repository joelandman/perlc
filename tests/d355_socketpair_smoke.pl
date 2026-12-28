# D355 smoke: socketpair(A, B, DOMAIN, TYPE, PROTO) — create a CONNECTED
# socket pair and attach the two ends to A and B in place.  perl's
# Socket::socketpair / the socketpair(2) syscall.  perlc had socket(), bind(),
# listen(), accept(), connect(), send(), recv(), shutdown() as emitCall
# builtins, but NO socketpair — `use Socket; socketpair($a,$b,AF_UNIX(),
# SOCK_STREAM(),0)` died "Undefined subroutine &main::socketpair".  Fixed:
# perl_socketpair_fh (socketpair(2) + fdopen + pv_attach_fh for both ends —
# the same mechanism socket()/pipe() use) + an emitCall dispatch case.
#
# Verified against real perl 5.44.  AF_UNIX socketpairs are anonymous (no
# ports, no filesystem), so the test is deterministic and sandbox-safe.
# syswrite/sysread are used (unbuffered) — perl's `print $fh` to a socket
# BUFFERS by default, which would deadlock a print-then-read test.
use strict;
use warnings;
use Socket;

# 1. basic creation + tie: returns 1, both ends defined
my ($a, $b);
my $r = socketpair($a, $b, AF_UNIX(), SOCK_STREAM(), 0);
print "1 r=", (defined $r ? $r : "U"),
      " a=", (defined $a ? "y" : "n"), " b=", (defined $b ? "y" : "n"), "\n";

# 2. connected round-trip: write $a, read it back from $b
my $w = syswrite($a, "hello");
my $buf;
my $n = sysread($b, $buf, 5);
print "2 w=", (defined $w ? $w : "U"), " n=", (defined $n ? $n : "U"),
      " data=", (defined $buf ? $buf : "U"), "\n";

# 3. an invalid domain/type returns undef (not a crash)
my ($e, $f);
my $bad = socketpair($e, $f, 999, 999, 0);
print "3 bad r=", (defined $bad ? $bad : "U"), "\n";