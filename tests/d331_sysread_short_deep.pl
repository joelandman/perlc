# D331 deep: repeated short reads drain a pipe exactly, a read larger than
# the pipe buffer returns what fits, the $fh->read method form, and a
# file-backed handle (the regular-file read shape).
use strict; use warnings;

# drain a pipe in small reads
pipe(my $r, my $w);
syswrite($w, "0123456789");
close $w;
my $got = "";
while (1) {
    my $b;
    my $n = sysread($r, $b, 3);
    last unless defined $n && $n > 0;
    $got .= $b;
}
print "1 drained=[$got]\n";
close $r;

# $fh->read method form
pipe(my $r2, my $w2);
syswrite($w2, "ab");
close $w2;
my $b2;
my $n2 = $r2->read($b2, 10);
print "2 method-read n=", (defined $n2 ? $n2 : "undef"), " buf=[$b2]\n";
close $r2;

# a regular file: read more than the file holds
open my $fh, '<', __FILE__ or die;
my $b3;
my $n3 = sysread($fh, $b3, 100000);
print "3 file-read n==$n3 positive=", ($n3 > 0 ? "y" : "n"), "\n";
my $n4 = sysread($fh, $b3, 10);
print "4 file-eof n=", (defined $n4 ? $n4 : "undef"), "\n";
close $fh;