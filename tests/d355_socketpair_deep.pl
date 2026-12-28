# D355 deep: socketpair beyond the smoke shapes — bidirectional streams,
# SOCK_DGRAM, multiple sequential transfers, a 1024-byte transfer with
# partial-read accumulation, two independent pairs (no cross-talk), and a
# pair created inside a sub whose handles are returned (lexical-handle
# lifetime across the return).  All verified byte-identical against real perl
# 5.44.  syswrite/sysread throughout (perl's `print $fh` to a socket BUFFERS
# by default and would deadlock a print-then-read test; these are unbuffered).
use strict;
use warnings;
use Socket;

my $buf;

# 1. bidirectional stream
my ($a, $b);
socketpair($a, $b, AF_UNIX(), SOCK_STREAM(), 0);
syswrite($a, "ping"); sysread($b, $buf, 4);
syswrite($b, "pong"); sysread($a, $buf, 4);
print "1 bidir: $buf\n";

# 2. SOCK_DGRAM pair
my ($c, $d);
my $dr = socketpair($c, $d, AF_UNIX(), SOCK_DGRAM(), 0);
print "2 dgram r=", (defined $dr ? $dr : "U"), "\n";
if (defined $dr) {
    my $w = syswrite($c, "dg");
    my $n = sysread($d, $buf, 2);
    print "2b w=", (defined $w ? $w : "U"), " n=", (defined $n ? $n : "U"),
          " data=", (defined $buf ? $buf : "U"), "\n";
}

# 3. multiple sequential transfers on one pair
my ($e, $f);
socketpair($e, $f, AF_UNIX(), SOCK_STREAM(), 0);
my $acc = "";
for my $msg ("one", "two", "three") {
    syswrite($e, $msg);
    sysread($f, $buf, length($msg));
    $acc .= $buf;
}
print "3 acc: $acc\n";

# 4. a 1024-byte transfer, accumulating partial reads
my ($g, $h);
socketpair($g, $h, AF_UNIX(), SOCK_STREAM(), 0);
my $big = "x" x 1024;
syswrite($g, $big);
my $got = "";
while (length($got) < 1024) {
    my $k = sysread($h, $buf, 1024 - length($got));
    last unless $k;
    $got .= $buf;
}
print "4 len=", length($got), " match=", ($got eq $big ? "y" : "n"), "\n";

# 5. two independent pairs do not cross-talk
my ($p1, $p2); my ($q1, $q2);
socketpair($p1, $p2, AF_UNIX(), SOCK_STREAM(), 0);
socketpair($q1, $q2, AF_UNIX(), SOCK_STREAM(), 0);
syswrite($p1, "P"); sysread($p2, $buf, 1); my $rp = $buf;
syswrite($q1, "Q"); sysread($q2, $buf, 1); my $rq = $buf;
print "5 p=$rp q=$rq\n";

# 6. a pair created in a sub, handles returned (lexical-handle lifetime)
sub make_pair {
    my ($x, $y);
    socketpair($x, $y, AF_UNIX(), SOCK_STREAM(), 0);
    return ($x, $y);
}
my ($m, $n2) = make_pair();
my $sw = syswrite($m, "sub");
my $sn = sysread($n2, $buf, 3);
print "6 sub w=", (defined $sw ? $sw : "U"), " n=", (defined $sn ? $sn : "U"),
      " data=", (defined $buf ? $buf : "U"), "\n";