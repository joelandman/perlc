# D331: real Perl's $fh->sysread / $fh->read is sysread(2): one read that
# returns however many bytes are available (short reads are normal, 0 at
# EOF). The old fread path ("fill the whole count or block to EOF") made
# every read short of the requested count hang — Mojo::IOLoop::Stream's
# 128 KiB chunk reads on an idle pipe never returned, and Prefork's
# reader sysread(4 MiB) never returned either.
use strict; use warnings;

pipe(my $r, my $w);
syswrite($w, "abc");
my $buf;
my $n = sysread($r, $buf, 100);       # short read: 3, not 100, not a hang
print "1 short-read n=$n buf=[$buf]\n";
close $w;
my $n2 = sysread($r, $buf, 100);      # EOF: 0
print "2 eof n=$n2\n";
close $r;

# the method form ($fh->sysread) — the shape IOLoop::Stream uses
pipe(my $r2, my $w2);
syswrite($w2, "xy");
close $w2;
my $buf2;
my $n3 = $r2->sysread($buf2, 100);
print "3 method-read n=", (defined $n3 ? $n3 : "undef"), " buf=[$buf2]\n";
close $r2;