# D328 deep: POLLPRI via the explicit import (Mojo::Util's own shape:
# `use IO::Poll qw(POLLIN POLLPRI)` — an explicit list REPLACES the default
# export, so both names must be listed), two fds in one _poll call, the
# timeout=0 poll shape, and _readable (Mojo::Util's consumer — called as
# _readable($timeout_ms, $fd), the IOLoop::Stream/Prefork shape).
use strict; use warnings;
use IO::Poll qw(POLLIN POLLPRI);
use Mojo::Util;

print "1 POLLPRI=", POLLPRI, "\n";

pipe(my $r1, my $w1);
pipe(my $r2, my $w2);
syswrite($w1, "a");
# r2 stays empty

my $fd1 = fileno($r1);
my $fd2 = fileno($r2);

# two fds, one ready
my @args = (50, $fd1, POLLIN, $fd2, POLLIN);
my $n = IO::Poll::_poll(@args);
print "2 two-fds ready=$n ev1=[$args[2]] ev2=[$args[4]]\n";

# timeout 0 on an empty pipe: nothing ready, no block
my @args2 = (0, $fd2, POLLIN);
my $n2 = IO::Poll::_poll(@args2);
print "3 timeout0 ready=$n2\n";

# _readable: (timeout, fd) — the Stream.pm/Prefork.pm call shape
print "4 readable1=", (Mojo::Util::_readable(0, $fd1) ? "y" : "n"), "\n";
print "5 readable2=", (Mojo::Util::_readable(0, $fd2) ? "y" : "n"), "\n";

my $buf;
sysread($r1, $buf, 1);
print "6 readable1-after-read=", (Mojo::Util::_readable(0, $fd1) ? "y" : "n"), "\n";

# a 1000ms timeout still returns immediately when ready
print "7 readable1-1000ms=", (Mojo::Util::_readable(1000, $fd1) ? "y" : "n"), "\n";

close $w1; close $w2; close $r1; close $r2;