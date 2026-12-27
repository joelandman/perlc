# D332: setsockopt is a perl parser keyword, not a CV — a bare
# `setsockopt $fh, ...` call must resolve as a builtin (the named-sub path
# died "Undefined subroutine"). OPTVAL semantics match perl's pp_ssockopt.
use strict; use warnings;
use Socket;

socket(my $s, PF_INET, SOCK_STREAM, 0) or die "socket: $!";

# paren form
my $ok = setsockopt($s, SOL_SOCKET, SO_REUSEADDR, 1);
print "1 reuseaddr=", ($ok ? 1 : 0), "\n";

# bareword keyword form (the shape that fell through to named-sub)
setsockopt $s, SOL_SOCKET, SO_KEEPALIVE, 1;
my $ok2 = setsockopt($s, SOL_SOCKET, SO_KEEPALIVE, 1);
print "2 keepalive=", ($ok2 ? 1 : 0), "\n";

close $s;