# D328: IO::Poll native — the POLL* constants (XS CODE refs in real perl,
# plain integers here) and _poll($timeout_ms, fd1, ev1, ...) over RAW fds
# (Mojo::Reactor::Poll passes fileno($fh)), with the in-place revents
# write-back one_tick depends on.
use strict; use warnings;
use IO::Poll;

print "1 POLLIN=", POLLIN, " POLLOUT=", POLLOUT, " POLLERR=", POLLERR, "\n";
print "2 POLLHUP=", POLLHUP, " POLLNVAL=", POLLNVAL, "\n";

pipe(my $r, my $w);
syswrite($w, "x");
my $fd = fileno($r);

my @args = (100, $fd, POLLIN);
my $n = IO::Poll::_poll(@args);
print "3 ready=$n fd-is-fileno=", ($args[1] == $fd ? "y" : "n"), " ev=[$args[2]]\n";

my $buf;
sysread($r, $buf, 1);
my @args2 = (0, $fd, POLLIN);
my $n2 = IO::Poll::_poll(@args2);
print "4 after-read ready=$n2 ev=[$args2[2]]\n";

close $w;
my @args3 = (0, $fd, POLLIN);
my $n3 = IO::Poll::_poll(@args3);
print "5 after-hup ready=$n3 ev=[$args3[2]]\n";

close $r;
close $w;