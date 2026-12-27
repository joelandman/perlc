# D332 deep: several socket types and options, the bareword form with a
# variable option value, SO_RCVBUF/SO_SNDBUF, and a UDP socket. TCP_NODELAY
# is NOT tested: real perl's Socket does not export it (defined &TCP_NODELAY
# is false), so there is no byte-comparable oracle for it.
use strict; use warnings;
use Socket;

socket(my $t, PF_INET, SOCK_STREAM, 0) or die "socket: $!";
socket(my $u, PF_INET, SOCK_DGRAM, 0) or die "socket: $!";

print "1 reuseaddr=", (setsockopt($t, SOL_SOCKET, SO_REUSEADDR, 1) ? 1 : 0), "\n";
print "2 broadcast=", (setsockopt($t, SOL_SOCKET, SO_BROADCAST, 1) ? 1 : 0), "\n";
print "3 oobinline=", (setsockopt($t, SOL_SOCKET, SO_OOBINLINE, 1) ? 1 : 0), "\n";
print "4 rcvbuf=", (setsockopt($t, SOL_SOCKET, SO_RCVBUF, 8192) ? 1 : 0), "\n";
print "5 sndbuf=", (setsockopt($t, SOL_SOCKET, SO_SNDBUF, 8192) ? 1 : 0), "\n";

# bareword form with a variable value
my $val = 1;
setsockopt $u, SOL_SOCKET, SO_REUSEADDR, $val;
print "6 udp-bareword-ok\n";

# reading the option back is NOT portable; just confirm the calls succeed
print "7 udp-reuseaddr=", (setsockopt($u, SOL_SOCKET, SO_REUSEADDR, 1) ? 1 : 0), "\n";

close $t;
close $u;